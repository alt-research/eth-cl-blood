/*
 * A narrow layer between libp2p_quic and two libraries: ngtcp2, which speaks QUIC, and OpenSSL,
 * which does TLS 1.3, signatures and random numbers.
 *
 * It decides nothing that needs judgement. It takes any certificate of the other side and leaves
 * it to Blood to refuse it before the next packet is sent. It keeps bytes at one place in memory
 * from the time they are given to ngtcp2 until the other side has them, and it turns the calls
 * that ngtcp2 makes into a list of events. It opens no sockets, reads no clock, and has no
 * variables but the state of each connection.
 *
 * The division between C and Blood, the order in which things are freed, and the way in which
 * packets are filled from several streams learn from quic_shim.c of the language Blood
 * (https://github.com/anomalyco/blood, pkg/quic), which has this notice:
 *
 * MIT License
 *
 * Copyright (c) 2026 Anomaly
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>

#ifdef __linux__
#include <netinet/udp.h>
#endif

/* What Linux calls them, for a C library that is older than they are. A kernel without them says so. */
#if defined(__linux__) && !defined(UDP_SEGMENT)
#define UDP_SEGMENT 103
#endif
#if defined(__linux__) && !defined(UDP_GRO)
#define UDP_GRO 104
#endif

#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>

#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

/* The name of this side in packets, which the other side puts into each of its own. */
#define ID_SIZE 8

/* How many pieces of a stream's bytes go into one call. */
#define MOST_PIECES 8

/* Small writes share a piece of this size. */
#define LEAST_PIECE 4096

/* What a stream may have waiting here. The rest of it waits in Blood. */
#define MOST_AHEAD 65536

/* The room for data that stays once Blood has taken it. Much more comes at once when a gap closes. */
#define MOST_ROOM 131072

/* The most packets that are taken from a socket or given to it in one call. */
#define MOST_AT_ONCE 64

/* What Blood reads and writes. libp2p_quic/engine.blood has the same structs. */

typedef struct {
    uint8_t ip[16]; /* The first four for IPv4. */
    uint16_t port;
    uint16_t is_v6;
} lq_place;

typedef struct {
    uint64_t stream_window;
    uint64_t window;
    uint64_t streams;
    uint64_t handshake;
    uint64_t idle;
    uint64_t keep_alive;
    uint64_t memory; /* How many bytes may be kept for a connection. */
    uint8_t secret[32];
} lq_settings;

typedef struct {
    uint64_t kind;
    uint64_t stream;
    uint64_t value;
    uint64_t size;
} lq_event;

typedef struct {
    uint64_t due;     /* When lq_wake has to be called. */
    uint64_t streams; /* How many streams this side may open now. */
    uint64_t patience; /* The time after which a packet without an answer is sent again. */
    uint64_t code;    /* Why it has ended, as the frame says that closes it. */
    uint64_t memory;  /* How many bytes are kept for it. */
    uint32_t is_done; /* The handshake is done. */
    uint32_t is_libp2p; /* Both sides named the protocol libp2p. */
    uint32_t is_application; /* The code is one of libp2p's, not of QUIC's. */
    uint32_t segment; /* The size of the packets that lq_write wrote, but for the last. */
    lq_place remote;  /* Where the other side is now. */
    uint32_t unused;
} lq_facts;

typedef struct {
    uint64_t start; /* Where it is in the buffer. */
    uint32_t size;
    uint32_t segment; /* It is several packets of this size, but for the last. */
    lq_place place;
    uint32_t unused;
} lq_packet;

_Static_assert(sizeof(size_t) == 8 && sizeof(lq_place) == 20 && sizeof(lq_settings) == 88, "layout");
_Static_assert(sizeof(lq_event) == 32 && sizeof(lq_facts) == 80 && sizeof(lq_packet) == 40, "layout");

enum { OPENED = 1, DATA, ENDED, RESET, STOPPED, GONE };

/* What became of a connection. */
enum { GOES_ON = 0, LEFT, FAILED, DROPPED, IDLE, LATE, UNPROVED };

/* ---------------------------------------------------------------- Keys, signatures and TLS */

EVP_PKEY *lq_key_new(void) { return EVP_EC_gen("P-256"); }

void lq_key_free(EVP_PKEY *key) { EVP_PKEY_free(key); }

/* The public key as certificates have it. Gives its size, or 0. */
size_t lq_key_public(const EVP_PKEY *key, uint8_t *out, size_t room) {
    int size = i2d_PUBKEY(key, NULL);
    if (size <= 0 || (size_t)size > room) return 0;
    return i2d_PUBKEY(key, &out) == size ? (size_t)size : 0;
}

/* Signs with ECDSA and SHA-256, in DER. Gives the size of the signature, or 0. */
size_t lq_key_sign(EVP_PKEY *key, const uint8_t *text, size_t size, uint8_t *out, size_t room) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    size_t length = room;
    int is_good = context != NULL && EVP_DigestSignInit(context, NULL, EVP_sha256(), NULL, key) == 1 &&
                  EVP_DigestSign(context, out, &length, text, size) == 1;
    EVP_MD_CTX_free(context);
    ERR_clear_error();
    return is_good ? length : 0;
}

/*
 * Whether a public key, as certificates have it, signed a text. The kind is 1 for ECDSA, 2 for
 * Ed25519, 3 for RSA with the padding of PKCS #1 v1.5 and 4 for RSA with PSS. The hash is 256, 384
 * or 512, and 0 for Ed25519. Keys that are weaker than 112 bits are refused.
 */
int lq_verify(uint32_t kind, uint32_t hash, const uint8_t *key, size_t key_size, const uint8_t *text,
              size_t text_size, const uint8_t *signature, size_t signature_size) {
    static const int types[5] = {0, EVP_PKEY_EC, EVP_PKEY_ED25519, EVP_PKEY_RSA, EVP_PKEY_RSA};
    const EVP_MD *digest = hash == 256 ? EVP_sha256() : hash == 384 ? EVP_sha384() : hash == 512 ? EVP_sha512() : NULL;
    const uint8_t *at = key;
    EVP_PKEY *public_key = NULL;
    EVP_MD_CTX *context = NULL;
    EVP_PKEY_CTX *details = NULL;
    int is_good = 0;
    if (kind < 1 || kind > 4 || (digest == NULL) != (kind == 2) || key_size > 65536) return 0;
    public_key = d2i_PUBKEY(NULL, &at, (long)key_size);
    context = EVP_MD_CTX_new();
    if (public_key != NULL && context != NULL && at == key + key_size && EVP_PKEY_get_base_id(public_key) == types[kind] &&
        EVP_PKEY_get_security_bits(public_key) >= 112 &&
        EVP_DigestVerifyInit(context, &details, digest, NULL, public_key) == 1 &&
        (kind != 4 || (EVP_PKEY_CTX_set_rsa_padding(details, RSA_PKCS1_PSS_PADDING) == 1 &&
                       EVP_PKEY_CTX_set_rsa_pss_saltlen(details, RSA_PSS_SALTLEN_DIGEST) == 1))) {
        is_good = EVP_DigestVerify(context, signature, signature_size, text, text_size) == 1;
    }
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(public_key);
    ERR_clear_error();
    return is_good;
}

static const uint8_t PROTOCOL[7] = {6, 'l', 'i', 'b', 'p', '2', 'p'};

/* The certificate is judged in Blood, before anything is sent after it. */
static int take_any_certificate(X509_STORE_CTX *store, void *unused) {
    (void)unused;
    X509_STORE_CTX_set_error(store, X509_V_OK);
    return 1;
}

static int choose_protocol(SSL *ssl, const uint8_t **out, uint8_t *out_size, const uint8_t *offered, unsigned int size,
                           void *unused) {
    (void)ssl;
    (void)unused;
    for (unsigned int at = 0; at < size; at += 1u + offered[at]) {
        if (size - at >= sizeof(PROTOCOL) && memcmp(offered + at, PROTOCOL, sizeof(PROTOCOL)) == 0) {
            *out = offered + at + 1;
            *out_size = sizeof(PROTOCOL) - 1;
            return SSL_TLSEXT_ERR_OK;
        }
    }
    return SSL_TLSEXT_ERR_ALERT_FATAL;
}

/* What all connections of one direction share. The key and the certificate, in DER, are those of
 * this side. */
SSL_CTX *lq_tls_new(EVP_PKEY *key, const uint8_t *certificate, size_t size, uint32_t is_server) {
    SSL_CTX *tls;
    if (size > 65536 || ngtcp2_crypto_ossl_init() != 0) return NULL;
    tls = SSL_CTX_new(is_server ? TLS_server_method() : TLS_client_method());
    if (tls == NULL) return NULL;
    SSL_CTX_set_verify(tls, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    SSL_CTX_set_cert_verify_callback(tls, take_any_certificate, NULL);
    SSL_CTX_set_max_cert_list(tls, 16384);
    SSL_CTX_set_options(tls, SSL_OP_NO_TICKET);
    SSL_CTX_set_session_cache_mode(tls, SSL_SESS_CACHE_OFF);
    if (is_server) SSL_CTX_set_alpn_select_cb(tls, choose_protocol, NULL);
    if (SSL_CTX_set_min_proto_version(tls, TLS1_3_VERSION) != 1 || SSL_CTX_set_max_proto_version(tls, TLS1_3_VERSION) != 1 ||
        SSL_CTX_set_num_tickets(tls, 0) != 1 ||
        SSL_CTX_set_ciphersuites(tls, "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256") != 1 ||
        SSL_CTX_set1_sigalgs_list(tls, "ecdsa_secp256r1_sha256:ecdsa_secp384r1_sha384:ecdsa_secp521r1_sha512:ed25519:"
                                       "rsa_pss_rsae_sha256:rsa_pss_rsae_sha384:rsa_pss_rsae_sha512:rsa_pkcs1_sha256") != 1 ||
        (!is_server && SSL_CTX_set_alpn_protos(tls, PROTOCOL, sizeof(PROTOCOL)) != 0) ||
        SSL_CTX_use_certificate_ASN1(tls, (int)size, certificate) != 1 || SSL_CTX_use_PrivateKey(tls, key) != 1 ||
        SSL_CTX_check_private_key(tls) != 1) {
        SSL_CTX_free(tls);
        ERR_clear_error();
        return NULL;
    }
    return tls;
}

void lq_tls_free(SSL_CTX *tls) { SSL_CTX_free(tls); }

static int show_nothing(SSL *ssl, void *unused) {
    (void)unused;
    SSL_certs_clear(ssl);
    return 1;
}

/* Only for tests: makes this side break a rule of libp2p. For 1 it shows no certificate, for 2 it
 * shows it twice, and for 3 it speaks something else. */
int32_t lq_tls_spoil(SSL_CTX *tls, uint32_t how) {
    static const uint8_t other[3] = {2, 'h', '3'};
    if (how == 1) SSL_CTX_set_cert_cb(tls, show_nothing, NULL);
    if (how == 2) return SSL_CTX_add1_chain_cert(tls, SSL_CTX_get0_certificate(tls)) == 1;
    if (how == 3) SSL_CTX_set_alpn_select_cb(tls, NULL, NULL);
    return how != 3 || SSL_CTX_set_alpn_protos(tls, other, sizeof(other)) == 0;
}

/* ------------------------------------------------------------------------------- Addresses */

typedef union {
    struct sockaddr any;
    struct sockaddr_in v4;
    struct sockaddr_in6 v6;
} address;

static socklen_t write_address(address *out, const lq_place *place) {
    memset(out, 0, sizeof(*out));
    if (place->is_v6) {
        out->v6.sin6_family = AF_INET6;
        out->v6.sin6_port = htons(place->port);
        memcpy(&out->v6.sin6_addr, place->ip, 16);
        return sizeof(out->v6);
    }
    out->v4.sin_family = AF_INET;
    out->v4.sin_port = htons(place->port);
    memcpy(&out->v4.sin_addr, place->ip, 4);
    return sizeof(out->v4);
}

/* An address of IPv4 inside one of IPv6 is given as what it is. */
static void read_address(lq_place *out, const struct sockaddr *from) {
    memset(out, 0, sizeof(*out));
    if (from->sa_family == AF_INET6) {
        struct sockaddr_in6 v6;
        memcpy(&v6, from, sizeof(v6));
        out->port = ntohs(v6.sin6_port);
        if (IN6_IS_ADDR_V4MAPPED(&v6.sin6_addr)) {
            memcpy(out->ip, (const uint8_t *)&v6.sin6_addr + 12, 4);
        } else {
            out->is_v6 = 1;
            memcpy(out->ip, &v6.sin6_addr, 16);
        }
    } else if (from->sa_family == AF_INET) {
        struct sockaddr_in v4;
        memcpy(&v4, from, sizeof(v4));
        out->port = ntohs(v4.sin_port);
        memcpy(out->ip, &v4.sin_addr, 4);
    }
}

/* ----------------------------------------------------------------------------- Connections */

/* A part of what this side sends on a stream. It stays where it is until the other side has it. */
typedef struct piece {
    struct piece *next;
    uint64_t end; /* The place in the stream behind its last byte. */
    size_t size;
    size_t room;
    uint8_t bytes[];
} piece;

typedef struct stream {
    int64_t id;
    struct stream *next, *previous; /* All streams of the connection. */
    struct stream *later;           /* The next one that has something to send. */
    piece *first, *last;
    piece *at; /* The first piece that isn't sent whole yet. */
    uint64_t pushed;
    uint64_t sent;
    uint8_t is_ending; /* Nothing comes after what was pushed. */
    uint8_t has_ended; /* The other side was told so. */
    uint8_t is_over;   /* Nothing more is sent. */
    uint8_t is_listed; /* It is among those that have something to send. */
} stream;

typedef struct {
    ngtcp2_conn *quic;
    ngtcp2_crypto_ossl_ctx *crypto;
    SSL *ssl;
    ngtcp2_crypto_conn_ref reference;
    ngtcp2_ccerr why; /* What to tell the other side after a failure. */
    ngtcp2_mem memory; /* Counts what ngtcp2 keeps for this connection. */
    size_t used, most_used;
    address local, remote;
    socklen_t local_size, remote_size;
    uint8_t secret[32];
    uint8_t is_server;
    uint8_t is_done;
    uint8_t has_no_random;
    uint8_t has_no_memory; /* ngtcp2 can only be asked to forget the connection now. */
    uint32_t segment;
    uint64_t now; /* The latest time that was given. */
    stream *streams;
    stream *first_listed, *last_listed;
    lq_event *events;
    size_t events_size, events_room, events_taken;
    uint8_t *bytes; /* The data of the events. */
    size_t bytes_size, bytes_room;
    uint64_t *names; /* Those that packets to this side may have. Each has a 1 behind it if it is new. */
    size_t names_size, names_room, names_taken;
} connection;

/*
 * The memory of a connection. The windows alone don't limit what ngtcp2 keeps: whoever leaves a gap behind
 * each byte that they send costs this side about 30 bytes for each byte of a window. If a connection has
 * used up its share, it ends. What waits to be sent, or for the other side to say that it has it, counts
 * too: whoever says so of all packets but the first keeps this side from freeing anything.
 */
typedef struct {
    _Alignas(max_align_t) size_t size;
} measure;

static void *more_memory(size_t size, void *user) {
    connection *c = user;
    measure *m;
    m = size > SIZE_MAX - sizeof(*m) || size + sizeof(*m) > c->most_used - c->used ? NULL : malloc(size + sizeof(*m));
    if (m == NULL) {
        c->has_no_memory = 1;
        return NULL;
    }
    m->size = size + sizeof(*m);
    c->used += m->size;
    return m + 1;
}

static void less_memory(void *old, void *user) {
    connection *c = user;
    measure *m;
    if (old == NULL) return;
    m = (measure *)old - 1;
    c->used -= m->size;
    free(m);
}

static void *clean_memory(size_t count, size_t size, void *user) {
    /* A product that is too large fails there too. */
    int is_sane = size == 0 || count <= SIZE_MAX / size;
    void *new = more_memory(is_sane ? count * size : SIZE_MAX, user);
    if (new != NULL) memset(new, 0, count * size);
    return new;
}

static void *other_memory(void *old, size_t size, void *user) {
    void *new = more_memory(size, user);
    if (new == NULL || old == NULL) return new;
    size_t before = ((measure *)old - 1)->size - sizeof(measure);
    memcpy(new, old, before < size ? before : size);
    less_memory(old, user);
    return new;
}

/* How many more bytes of this side may be kept. A quarter of the share is left for ngtcp2, so that a stream
 * has to wait then, and the connection goes on. None if a new piece isn't worth it. */
static size_t room_left(const connection *c) {
    size_t most = c->most_used - c->most_used / 4;
    size_t left = c->used < most ? most - c->used : 0;
    return left < sizeof(piece) + LEAST_PIECE ? 0 : left - sizeof(piece);
}

static void free_piece(connection *c, piece *old) {
    c->used -= sizeof(piece) + old->room;
    free(old);
}

static int add_event(connection *c, uint64_t kind, int64_t id, uint64_t value, uint64_t size) {
    if (c->events_size == c->events_room) {
        size_t room = c->events_room == 0 ? 16 : 2 * c->events_room;
        lq_event *more = realloc(c->events, room * sizeof(lq_event));
        if (more == NULL) return NGTCP2_ERR_CALLBACK_FAILURE;
        c->events = more;
        c->events_room = room;
    }
    c->events[c->events_size++] = (lq_event){kind, (uint64_t)id, value, size};
    return 0;
}

static int add_data(connection *c, int64_t id, const uint8_t *data, size_t size) {
    lq_event *last = c->events_size > c->events_taken ? &c->events[c->events_size - 1] : NULL;
    size_t start = c->bytes_size;
    if (c->bytes_room - c->bytes_size < size) {
        size_t room = c->bytes_room == 0 ? 4096 : c->bytes_room;
        uint8_t *more;
        while (room - c->bytes_size < size) room *= 2;
        more = realloc(c->bytes, room);
        if (more == NULL) return NGTCP2_ERR_CALLBACK_FAILURE;
        c->bytes = more;
        c->bytes_room = room;
    }
    memcpy(c->bytes + start, data, size);
    c->bytes_size += size;
    if (last != NULL && last->kind == DATA && last->stream == (uint64_t)id) {
        last->size += size;
        return 0;
    }
    return add_event(c, DATA, id, start, size);
}

static int has_work(const stream *s) {
    return !s->is_over && (s->sent < s->pushed || (s->is_ending && !s->has_ended));
}

static void list(connection *c, stream *s) {
    if (s->is_listed || !has_work(s)) return;
    s->is_listed = 1;
    s->later = NULL;
    if (c->last_listed != NULL) c->last_listed->later = s;
    else c->first_listed = s;
    c->last_listed = s;
}

static void unlist(connection *c, stream *s) {
    stream *before = NULL;
    if (!s->is_listed) return;
    for (stream *at = c->first_listed; at != s; at = at->later) before = at;
    if (before != NULL) before->later = s->later;
    else c->first_listed = s->later;
    if (c->last_listed == s) c->last_listed = before;
    s->later = NULL;
    s->is_listed = 0;
}

static stream *add_stream(connection *c) {
    stream *s = calloc(1, sizeof(stream));
    if (s == NULL) return NULL;
    s->next = c->streams;
    if (c->streams != NULL) c->streams->previous = s;
    c->streams = s;
    return s;
}

/* Sends nothing more of a stream. What ngtcp2 has of it stays until it says that the stream is
 * gone. */
static void stop_stream(connection *c, stream *s) {
    if (s->is_over) return;
    s->is_over = 1;
    unlist(c, s);
}

static void free_stream(connection *c, stream *s) {
    stop_stream(c, s);
    while (s->first != NULL) {
        piece *next = s->first->next;
        free_piece(c, s->first);
        s->first = next;
    }
    if (s->next != NULL) s->next->previous = s->previous;
    if (s->previous != NULL) s->previous->next = s->next;
    else c->streams = s->next;
    free(s);
}

static ngtcp2_conn *quic_of(ngtcp2_crypto_conn_ref *reference) { return ((connection *)reference->user_data)->quic; }

static void on_random(uint8_t *out, size_t size, const ngtcp2_rand_ctx *context) {
    if (RAND_bytes(out, (int)size) != 1) {
        memset(out, 0, size);
        ((connection *)context->native_handle)->has_no_random = 1;
    }
}

static uint64_t number_of(const ngtcp2_cid *id) {
    uint64_t number = 0;
    for (size_t i = 0; i < ID_SIZE; i++) number = number << 8 | id->data[i];
    return number;
}

static int add_name(connection *c, const ngtcp2_cid *id, uint64_t is_new) {
    if (c->names_size == c->names_room) {
        size_t room = c->names_room == 0 ? 16 : 2 * c->names_room;
        uint64_t *more = realloc(c->names, room * sizeof(uint64_t));
        if (more == NULL) return NGTCP2_ERR_CALLBACK_FAILURE;
        c->names = more;
        c->names_room = room;
    }
    c->names[c->names_size] = number_of(id);
    c->names[c->names_size + 1] = is_new;
    c->names_size += 2;
    return 0;
}

static int make_id(connection *c, ngtcp2_cid *id, uint8_t *token) {
    id->datalen = ID_SIZE;
    if (RAND_bytes(id->data, ID_SIZE) != 1 ||
        (token != NULL && ngtcp2_crypto_generate_stateless_reset_token(token, c->secret, sizeof(c->secret), id) != 0)) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    return add_name(c, id, 1);
}

static int on_new_id(ngtcp2_conn *quic, ngtcp2_cid *id, ngtcp2_stateless_reset_token *token, size_t size, void *user) {
    (void)quic;
    return size == ID_SIZE ? make_id(user, id, token->data) : NGTCP2_ERR_CALLBACK_FAILURE;
}

static int on_old_id(ngtcp2_conn *quic, const ngtcp2_cid *id, void *user) {
    (void)quic;
    return id->datalen == ID_SIZE ? add_name(user, id, 0) : 0;
}

static int on_done(ngtcp2_conn *quic, void *user) {
    (void)quic;
    ((connection *)user)->is_done = 1;
    return 0;
}

static int on_open(ngtcp2_conn *quic, int64_t id, void *user) {
    stream *s = add_stream(user);
    if (s == NULL) return NGTCP2_ERR_CALLBACK_FAILURE;
    s->id = id;
    if (ngtcp2_conn_set_stream_user_data(quic, id, s) != 0) return NGTCP2_ERR_CALLBACK_FAILURE;
    return add_event(user, OPENED, id, 0, 0);
}

static int on_data(ngtcp2_conn *quic, uint32_t flags, int64_t id, uint64_t offset, const uint8_t *data, size_t size,
                   void *user, void *of_stream) {
    (void)quic;
    (void)offset;
    (void)of_stream;
    if (size > 0 && add_data(user, id, data, size) != 0) return NGTCP2_ERR_CALLBACK_FAILURE;
    return flags & NGTCP2_STREAM_DATA_FLAG_FIN ? add_event(user, ENDED, id, 0, 0) : 0;
}

static int on_acked(ngtcp2_conn *quic, int64_t id, uint64_t offset, uint64_t size, void *user, void *of_stream) {
    connection *c = user;
    stream *s = of_stream;
    (void)quic;
    (void)id;
    if (s == NULL) return 0;
    while (s->first != NULL && s->first->end <= offset + size) {
        piece *next = s->first->next;
        free_piece(c, s->first);
        s->first = next;
        if (next == NULL) s->last = NULL;
    }
    return 0;
}

static int on_reset(ngtcp2_conn *quic, int64_t id, uint64_t size, uint64_t code, void *user, void *of_stream) {
    (void)quic;
    (void)size;
    (void)of_stream;
    return add_event(user, RESET, id, code, 0);
}

static int on_stopped(ngtcp2_conn *quic, int64_t id, uint64_t code, void *user, void *of_stream) {
    (void)quic;
    if (of_stream != NULL) stop_stream(user, of_stream);
    return add_event(user, STOPPED, id, code, 0);
}

static int on_gone(ngtcp2_conn *quic, uint32_t flags, int64_t id, uint64_t code, uint64_t own_code, void *user,
                   void *of_stream) {
    (void)quic;
    (void)flags;
    (void)code;
    (void)own_code;
    if (of_stream != NULL) free_stream(user, of_stream);
    return add_event(user, GONE, id, 0, 0);
}

static int on_more_of_stream(ngtcp2_conn *quic, int64_t id, uint64_t most, void *user, void *of_stream) {
    (void)quic;
    (void)id;
    (void)most;
    if (of_stream != NULL) list(user, of_stream);
    return 0;
}

void lq_free(connection *c) {
    if (c == NULL) return;
    if (c->ssl != NULL) SSL_set_app_data(c->ssl, NULL);
    ngtcp2_conn_del(c->quic);
    ngtcp2_crypto_ossl_ctx_del(c->crypto);
    SSL_free(c->ssl);
    while (c->streams != NULL) free_stream(c, c->streams);
    free(c->events);
    free(c->bytes);
    free(c->names);
    OPENSSL_cleanse(c, sizeof(*c));
    free(c);
}

static connection *new_connection(SSL_CTX *tls, const lq_place *remote, const lq_settings *settings, uint8_t is_server) {
    /* The system knows the address of the only socket, and ngtcp2 just wants it to stay the same. */
    const lq_place local = {.is_v6 = remote->is_v6};
    connection *c = calloc(1, sizeof(connection));
    if (c == NULL) return NULL;
    c->is_server = is_server;
    c->local_size = write_address(&c->local, &local);
    c->remote_size = write_address(&c->remote, remote);
    memcpy(c->secret, settings->secret, sizeof(c->secret));
    ngtcp2_ccerr_default(&c->why);
    c->most_used = settings->memory;
    c->memory = (ngtcp2_mem){c, more_memory, less_memory, clean_memory, other_memory};
    c->reference.get_conn = quic_of;
    c->reference.user_data = c;
    c->ssl = SSL_new(tls);
    if (c->ssl == NULL) {
        lq_free(c);
        return NULL;
    }
    SSL_set_app_data(c->ssl, &c->reference);
    if (is_server) SSL_set_accept_state(c->ssl);
    else SSL_set_connect_state(c->ssl);
    if ((is_server ? ngtcp2_crypto_ossl_configure_server_session(c->ssl)
                   : ngtcp2_crypto_ossl_configure_client_session(c->ssl)) != 0 ||
        ngtcp2_crypto_ossl_ctx_new(&c->crypto, c->ssl) != 0) {
        lq_free(c);
        return NULL;
    }
    return c;
}

static void fill(connection *c, ngtcp2_callbacks *calls, ngtcp2_settings *options, ngtcp2_transport_params *offer,
                 const lq_settings *settings, uint64_t now) {
    c->now = now;
    memset(calls, 0, sizeof(*calls));
    calls->client_initial = c->is_server ? NULL : ngtcp2_crypto_client_initial_cb;
    calls->recv_retry = c->is_server ? NULL : ngtcp2_crypto_recv_retry_cb;
    calls->recv_client_initial = c->is_server ? ngtcp2_crypto_recv_client_initial_cb : NULL;
    calls->recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
    calls->encrypt = ngtcp2_crypto_encrypt_cb;
    calls->decrypt = ngtcp2_crypto_decrypt_cb;
    calls->hp_mask = ngtcp2_crypto_hp_mask_cb;
    calls->update_key = ngtcp2_crypto_update_key_cb;
    calls->delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
    calls->delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
    calls->get_path_challenge_data2 = ngtcp2_crypto_get_path_challenge_data2_cb;
    calls->version_negotiation = ngtcp2_crypto_version_negotiation_cb;
    calls->rand = on_random;
    calls->get_new_connection_id2 = on_new_id;
    calls->remove_connection_id = on_old_id;
    calls->handshake_completed = on_done;
    calls->stream_open = on_open;
    calls->recv_stream_data = on_data;
    calls->acked_stream_data_offset = on_acked;
    calls->stream_reset = on_reset;
    calls->recv_stop_sending = on_stopped;
    calls->stream_close2 = on_gone;
    calls->extend_max_stream_data = on_more_of_stream;

    ngtcp2_settings_default(options);
    options->initial_ts = now;
    options->handshake_timeout = settings->handshake;
    options->max_tx_udp_payload_size = 1452;
    options->rand_ctx.native_handle = c;

    ngtcp2_transport_params_default(offer);
    offer->max_idle_timeout = settings->idle;
    offer->initial_max_data = settings->window;
    offer->initial_max_stream_data_bidi_local = settings->stream_window;
    offer->initial_max_stream_data_bidi_remote = settings->stream_window;
    offer->initial_max_streams_bidi = settings->streams;
    offer->active_connection_id_limit = 4;
    offer->disable_active_migration = 1;
}

static int finish_new(connection *c, int result, uint64_t keep_alive) {
    if (result != 0) return 0;
    ngtcp2_conn_set_tls_native_handle(c->quic, c->crypto);
    ngtcp2_conn_set_keep_alive_timeout(c->quic, keep_alive);
    return 1;
}

static ngtcp2_path path_of(connection *c) {
    ngtcp2_path path = {{&c->local.any, c->local_size}, {&c->remote.any, c->remote_size}, NULL};
    return path;
}

/* A connection of the side that dials. */
connection *lq_dial(SSL_CTX *tls, const lq_place *remote, const lq_settings *settings, uint64_t now) {
    connection *c = new_connection(tls, remote, settings, 0);
    ngtcp2_callbacks calls;
    ngtcp2_settings options;
    ngtcp2_transport_params offer;
    ngtcp2_cid theirs, ours;
    ngtcp2_path path;
    if (c == NULL) return NULL;
    fill(c, &calls, &options, &offer, settings, now);
    path = path_of(c);
    theirs.datalen = 16;
    if (RAND_bytes(theirs.data, 16) != 1 || make_id(c, &ours, NULL) != 0 ||
        !finish_new(c, ngtcp2_conn_client_new(&c->quic, &theirs, &ours, &path, NGTCP2_PROTO_VER_V1, &calls, &options, &offer,
                                              &c->memory, c), settings->keep_alive)) {
        lq_free(c);
        return NULL;
    }
    return c;
}

/*
 * A connection of the side that is dialed, for its first packet, which has to be given to lq_read
 * after this. If it has a token that was found good, original is the name that the first packet had
 * before it, else it is empty. Nothing if such a packet can't start a connection.
 */
connection *lq_listen(SSL_CTX *tls, const uint8_t *packet, size_t size, const uint8_t *original, size_t original_size,
                      const lq_place *remote, const lq_settings *settings, uint64_t now) {
    connection *c;
    ngtcp2_callbacks calls;
    ngtcp2_settings options;
    ngtcp2_transport_params offer;
    ngtcp2_pkt_hd head;
    ngtcp2_cid ours;
    ngtcp2_path path;
    if (ngtcp2_accept(&head, packet, size) != 0 || original_size > NGTCP2_MAX_CIDLEN) return NULL;
    c = new_connection(tls, remote, settings, 1);
    if (c == NULL) return NULL;
    fill(c, &calls, &options, &offer, settings, now);
    path = path_of(c);
    offer.original_dcid = head.dcid;
    offer.original_dcid_present = 1;
    if (original_size > 0) {
        ngtcp2_cid_init(&offer.original_dcid, original, original_size);
        offer.retry_scid = head.dcid;
        offer.retry_scid_present = 1;
        options.token = head.token;
        options.tokenlen = head.tokenlen;
        options.token_type = NGTCP2_TOKEN_TYPE_RETRY;
    }
    offer.stateless_reset_token_present = 1;
    if (make_id(c, &ours, offer.stateless_reset_token) != 0 ||
        !finish_new(c, ngtcp2_conn_server_new(&c->quic, &head.scid, &ours, &path, head.version, &calls, &options, &offer,
                                              &c->memory, c), settings->keep_alive)) {
        lq_free(c);
        return NULL;
    }
    return c;
}

static int32_t outcome(connection *c, int result) {
    const ngtcp2_ccerr *said;
    if (c->has_no_memory || ngtcp2_err_is_fatal(result)) return DROPPED;
    if (c->has_no_random) result = NGTCP2_ERR_INTERNAL;
    switch (result) {
    case 0:
        return GOES_ON;
    case NGTCP2_ERR_DRAINING:
        said = ngtcp2_conn_get_ccerr2(c->quic);
        c->why.type = said->type;
        c->why.error_code = said->error_code;
        return LEFT;
    case NGTCP2_ERR_DROP_CONN:
    case NGTCP2_ERR_CLOSING:
        return DROPPED;
    case NGTCP2_ERR_RETRY:
        /* The first packet has only a later part of the greeting of TLS. ngtcp2 does not keep it
         * for somebody who has not proved an address. */
        return UNPROVED;
    case NGTCP2_ERR_IDLE_CLOSE:
        return IDLE;
    case NGTCP2_ERR_HANDSHAKE_TIMEOUT:
        return LATE;
    case NGTCP2_ERR_CRYPTO:
        ngtcp2_ccerr_set_tls_alert(&c->why, ngtcp2_conn_get_tls_alert2(c->quic), NULL, 0);
        break;
    default:
        ngtcp2_ccerr_set_liberr(&c->why, result, NULL, 0);
    }
    ERR_clear_error();
    return FAILED;
}

/* ngtcp2 stops the whole program if the time goes back, so for it that never happens. */
static uint64_t later(connection *c, uint64_t now) {
    if (now > c->now) c->now = now;
    return c->now;
}

/* Takes a packet that came from some place. */
int32_t lq_read(connection *c, const uint8_t *packet, size_t size, const lq_place *from, uint64_t now) {
    address remote;
    ngtcp2_path path = path_of(c);
    ngtcp2_pkt_info info = {0};
    if (c->has_no_memory) return DROPPED;
    path.remote.addrlen = write_address(&remote, from);
    path.remote.addr = &remote.any;
    return outcome(c, ngtcp2_conn_read_pkt(c->quic, &path, &info, packet, size, later(c, now)));
}

/* Has to be called when the time has come that lq_look says. */
int32_t lq_wake(connection *c, uint64_t now) {
    if (c->has_no_memory) return DROPPED;
    return outcome(c, ngtcp2_conn_handle_expiry(c->quic, later(c, now)));
}

/* What was taken into a packet. */
static void advance(connection *c, stream *s, size_t taken, int is_last) {
    s->sent += taken;
    while (s->at != NULL && s->at->end <= s->sent) s->at = s->at->next;
    if (is_last && s->sent == s->pushed) s->has_ended = 1;
    /* The others get their turn. */
    unlist(c, s);
    list(c, s);
}

static ngtcp2_ssize write_one(ngtcp2_conn *quic, ngtcp2_path *path, ngtcp2_pkt_info *info, uint8_t *out, size_t room,
                              ngtcp2_tstamp now, void *user) {
    connection *c = user;
    for (;;) {
        stream *s = c->first_listed;
        ngtcp2_vec pieces[MOST_PIECES];
        size_t count = 0;
        uint64_t given = 0;
        uint32_t flags = NGTCP2_WRITE_STREAM_FLAG_NONE;
        ngtcp2_ssize taken = -1;
        ngtcp2_ssize result;
        if (s != NULL) {
            for (piece *at = s->at; at != NULL && count < MOST_PIECES; at = at->next) {
                size_t skip = (size_t)(s->sent + given - (at->end - at->size));
                pieces[count].base = at->bytes + skip;
                pieces[count].len = at->size - skip;
                given += pieces[count++].len;
            }
            if (s->is_ending && s->sent + given == s->pushed) flags |= NGTCP2_WRITE_STREAM_FLAG_FIN;
            if (s->later != NULL) flags |= NGTCP2_WRITE_STREAM_FLAG_MORE;
        }
        result = ngtcp2_conn_writev_stream(quic, path, info, out, room, &taken, flags, s != NULL ? s->id : -1, pieces, count,
                                           now);
        if (s != NULL && taken >= 0) advance(c, s, (size_t)taken, (flags & NGTCP2_WRITE_STREAM_FLAG_FIN) != 0);
        if (s == NULL || (result != NGTCP2_ERR_WRITE_MORE && result != NGTCP2_ERR_STREAM_DATA_BLOCKED &&
                          result != NGTCP2_ERR_STREAM_SHUT_WR && result != NGTCP2_ERR_STREAM_NOT_FOUND)) {
            return result;
        }
        /* This is said only if the limit of the stream itself is reached, not that of all together. */
        if (result == NGTCP2_ERR_STREAM_DATA_BLOCKED) unlist(c, s);
        else if (result != NGTCP2_ERR_WRITE_MORE) stop_stream(c, s);
    }
}

/*
 * Writes packets that go to one place, all of the same size but for the last one. Their size
 * altogether is in written. Nothing is written if nothing may be sent now.
 */
int32_t lq_write(connection *c, uint8_t *out, size_t room, lq_place *to, size_t *written, uint64_t now) {
    ngtcp2_path_storage path;
    ngtcp2_pkt_info info;
    size_t segment = 0;
    size_t least = ngtcp2_conn_get_path_max_tx_udp_payload_size2(c->quic);
    size_t quantum = ngtcp2_conn_get_send_quantum2(c->quic);
    ngtcp2_ssize result;
    *written = 0;
    if (c->has_no_memory) return DROPPED;
    if (room < least) return GOES_ON;
    now = later(c, now);
    ngtcp2_path_storage_zero(&path);
    result = ngtcp2_conn_write_aggregate_pkt2(c->quic, &path.path, &info, out, room < quantum ? room : quantum, &segment,
                                              write_one, 0, now);
    if (result > 0) {
        read_address(to, path.path.remote.addr);
        ngtcp2_conn_update_pkt_tx_time(c->quic, now);
        *written = (size_t)result;
        c->segment = (uint32_t)segment;
    }
    return outcome(c, result < 0 ? (int)result : 0);
}

/*
 * Writes the last packet, which tells the other side that and why the connection ends: the
 * failure that there was for kind 0, an alert of TLS for 1, and a code of libp2p for 2. Gives its
 * size, or 0 if there is nothing to say.
 */
size_t lq_close(connection *c, uint32_t kind, uint64_t code, uint8_t *out, size_t room, lq_place *to, uint64_t now) {
    ngtcp2_path_storage path;
    ngtcp2_pkt_info info;
    ngtcp2_ssize result;
    if (c->has_no_memory || room < NGTCP2_MAX_UDP_PAYLOAD_SIZE) return 0;
    if (kind == 1) ngtcp2_ccerr_set_tls_alert(&c->why, (uint8_t)code, NULL, 0);
    if (kind == 2) ngtcp2_ccerr_set_application_error(&c->why, code, NULL, 0);
    ngtcp2_path_storage_zero(&path);
    result = ngtcp2_conn_write_connection_close(c->quic, &path.path, &info, out, room, &c->why, later(c, now));
    if (result <= 0) return 0;
    read_address(to, path.path.remote.addr);
    return (size_t)result;
}

void lq_look(connection *c, lq_facts *out) {
    const uint8_t *protocol = NULL;
    unsigned int size = 0;
    memset(out, 0, sizeof(*out));
    out->due = ngtcp2_conn_get_expiry2(c->quic);
    out->streams = ngtcp2_conn_get_streams_bidi_left2(c->quic);
    out->patience = ngtcp2_conn_get_pto2(c->quic);
    out->code = c->why.error_code;
    out->memory = c->used;
    out->is_done = c->is_done;
    out->is_application = c->why.type == NGTCP2_CCERR_TYPE_APPLICATION;
    out->segment = c->segment;
    read_address(&out->remote, ngtcp2_conn_get_path2(c->quic)->remote.addr);
    /* OpenSSL refuses a name that nobody has offered, so what this finds is that there is none. */
    SSL_get0_alpn_selected(c->ssl, &protocol, &size);
    out->is_libp2p = size == sizeof(PROTOCOL) - 1 && memcmp(protocol, PROTOCOL + 1, size) == 0;
}

/* The first certificate of the other side, in DER, if it fits. Gives how many there are, and the
 * size of the first. */
uint32_t lq_certificate(connection *c, uint8_t *out, size_t room, size_t *size) {
    X509 *first = SSL_get0_peer_certificate(c->ssl);
    STACK_OF(X509) *all = SSL_get_peer_cert_chain(c->ssl);
    int count = all == NULL ? 0 : sk_X509_num(all);
    int length;
    *size = 0;
    if (first == NULL) return 0;
    length = i2d_X509(first, NULL);
    if (length > 0 && (size_t)length <= room) i2d_X509(first, &out);
    *size = length > 0 ? (size_t)length : 0;
    /* The list of the side that was dialed leaves out the first. */
    return (uint32_t)(c->is_server ? count + 1 : count);
}

/* A name for this side that packets may have from now on, for which it gives 1, or may not have
 * any more, for which it gives 2. 0 if nothing has changed. */
int32_t lq_name(connection *c, uint64_t *number) {
    if (c->names_taken == c->names_size) {
        c->names_taken = c->names_size = 0;
        return 0;
    }
    *number = c->names[c->names_taken];
    c->names_taken += 2;
    return c->names[c->names_taken - 1] == 1 ? 1 : 2;
}

/* The next event, if there is one. */
int32_t lq_next(connection *c, lq_event *out) {
    if (c->events_taken == c->events_size) {
        c->events_taken = c->events_size = c->bytes_size = 0;
        if (c->bytes_room > MOST_ROOM) {
            free(c->bytes);
            c->bytes = NULL;
            c->bytes_room = 0;
        }
        return 0;
    }
    *out = c->events[c->events_taken++];
    return 1;
}

/* The bytes of an event with data. They are there until lq_next has said that there are no more
 * events. */
int32_t lq_take(connection *c, uint64_t start, uint8_t *out, size_t size) {
    if (start > c->bytes_size || size > c->bytes_size - start) return 0;
    memcpy(out, c->bytes + start, size);
    return 1;
}

/* Opens a stream, and gives its number, or -1 if there may be no more now. */
int64_t lq_open(connection *c) {
    stream *s = c->has_no_memory ? NULL : add_stream(c);
    if (s == NULL) return -1;
    if (ngtcp2_conn_open_bidi_stream(c->quic, &s->id, s) != 0) {
        free_stream(c, s);
        return -1;
    }
    return s->id;
}

/* Copies bytes to the end of a stream, where they stay. Gives how many. */
static size_t keep(connection *c, stream *s, const uint8_t *bytes, size_t size) {
    piece *last = s->last;
    if (last == NULL || last->size == last->room) {
        size_t room = size < LEAST_PIECE ? LEAST_PIECE : size;
        size_t left = room_left(c);
        if (left == 0) return 0;
        if (room > left) room = left;
        last = malloc(sizeof(piece) + room);
        if (last == NULL) return 0;
        c->used += sizeof(piece) + room;
        last->next = NULL;
        last->end = s->pushed;
        last->size = 0;
        last->room = room;
        if (s->last != NULL) s->last->next = last;
        else s->first = last;
        s->last = last;
    }
    if (size > last->room - last->size) size = last->room - last->size;
    memcpy(last->bytes + last->size, bytes, size);
    last->size += size;
    last->end += size;
    s->pushed += size;
    if (s->at == NULL) s->at = last;
    return size;
}

/*
 * Leaves bytes to be sent on a stream, and nothing after them if they are the last. It takes no
 * more than MOST_AHEAD that are in no packet yet. Gives how many it took, or -1 if the stream is
 * gone or sends nothing more.
 */
int64_t lq_push(connection *c, int64_t id, const uint8_t *bytes, size_t size, uint32_t is_last) {
    stream *s = ngtcp2_conn_get_stream_user_data2(c->quic, id);
    uint64_t waiting;
    size_t fits, taken = 0;
    if (s == NULL || s->is_over || s->is_ending) return -1;
    waiting = s->pushed - s->sent;
    fits = waiting >= MOST_AHEAD ? 0 : (size_t)(MOST_AHEAD - waiting);
    if (fits > size) fits = size;
    while (taken < fits) {
        size_t more = keep(c, s, bytes + taken, fits - taken);
        if (more == 0) break;
        taken += more;
    }
    if (is_last && taken == size) s->is_ending = 1;
    list(c, s);
    return (int64_t)taken;
}

/* How many bytes of a stream are in no packet yet, and how many more may be sent on it now: what the other side
 * takes, or nothing if there is no room to keep them. */
uint64_t lq_waiting(connection *c, int64_t id, uint64_t *room) {
    stream *s = ngtcp2_conn_get_stream_user_data2(c->quic, id);
    uint64_t all;
    *room = 0;
    if (s == NULL || s->is_over) return 0;
    *room = ngtcp2_conn_get_max_stream_data_left2(c->quic, id);
    all = ngtcp2_conn_get_max_data_left2(c->quic);
    if (all < *room) *room = all;
    if (room_left(c) == 0) *room = 0;
    return s->pushed - s->sent;
}

/* Gives up a stream in both directions. */
void lq_shut(connection *c, int64_t id) {
    stream *s = ngtcp2_conn_get_stream_user_data2(c->quic, id);
    if (s != NULL) stop_stream(c, s);
    if (c->has_no_memory) return;
    ngtcp2_conn_shutdown_stream(c->quic, 0, id, 0);
}

/* Lets the other side send more on a stream, on all streams together, and open more streams. */
void lq_allow(connection *c, int64_t id, uint64_t of_stream, uint64_t of_all, uint64_t streams) {
    if (c->has_no_memory) return;
    if (of_stream > 0) ngtcp2_conn_extend_max_stream_offset(c->quic, id, of_stream);
    if (of_all > 0) ngtcp2_conn_extend_max_offset(c->quic, of_all);
    if (streams > 0) ngtcp2_conn_extend_max_streams_bidi(c->quic, (size_t)streams);
}

/* --------------------------------------------------------------- Answers without connections */

/*
 * Asks the sender of a first packet to come again with a token, which proves that it gets what is
 * sent to its address. theirs is the name that the packet gives its sender, and original the one
 * that it is addressed to. Gives the size of the packet to send, or 0.
 */
size_t lq_retry(const uint8_t *secret, const lq_place *to, uint32_t version, const uint8_t *theirs, size_t theirs_size,
                const uint8_t *original, size_t original_size, uint8_t *out, size_t room, uint64_t now) {
    uint8_t token[NGTCP2_CRYPTO_MAX_RETRY_TOKENLEN2];
    ngtcp2_cid peer, first, ours;
    address remote;
    socklen_t remote_size = write_address(&remote, to);
    ngtcp2_ssize token_size, size;
    if (theirs_size > NGTCP2_MAX_CIDLEN || original_size > NGTCP2_MAX_CIDLEN) return 0;
    ngtcp2_cid_init(&peer, theirs, theirs_size);
    ngtcp2_cid_init(&first, original, original_size);
    ours.datalen = ID_SIZE;
    if (RAND_bytes(ours.data, ID_SIZE) != 1) return 0;
    token_size =
        ngtcp2_crypto_generate_retry_token2(token, secret, 32, version, &remote.any, remote_size, &ours, &first, now);
    if (token_size < 0) return 0;
    size = ngtcp2_crypto_write_retry(out, room, version, &peer, &ours, &first, token, (size_t)token_size);
    return size < 0 ? 0 : (size_t)size;
}

/*
 * Whether a first packet has a token that this side gave to the same address no longer than life
 * ago. original gets the name that the packet before it was addressed to, of which it gives the
 * size. 0 if the packet has no token, and -1 if it isn't good.
 */
int32_t lq_token(const uint8_t *secret, const lq_place *from, const uint8_t *packet, size_t size, uint8_t *original,
                 uint64_t life, uint64_t now) {
    ngtcp2_pkt_hd head;
    ngtcp2_cid first;
    address remote;
    socklen_t remote_size = write_address(&remote, from);
    if (ngtcp2_accept(&head, packet, size) != 0) return -1;
    /* Another server may have given a token for later, which says nothing here. */
    if (head.tokenlen == 0 || head.token[0] != NGTCP2_CRYPTO_TOKEN_MAGIC_RETRY2) return 0;
    if (ngtcp2_crypto_verify_retry_token2(&first, head.token, head.tokenlen, secret, 32, head.version, &remote.any,
                                          remote_size, &head.dcid, life, now) != 0) {
        return -1;
    }
    memcpy(original, first.data, first.datalen);
    return (int32_t)first.datalen;
}

/*
 * Tells the sender of a packet for a connection that isn't there any more to forget it. Only who
 * had the connection can tell this packet from noise. Its size is the one of out.
 */
int32_t lq_forget(const uint8_t *secret, uint64_t number, uint8_t *out, size_t size) {
    ngtcp2_cid id;
    ngtcp2_stateless_reset_token token;
    uint8_t noise[64];
    if (size < NGTCP2_STATELESS_RESET_TOKENLEN + NGTCP2_MIN_STATELESS_RESET_RANDLEN ||
        size > NGTCP2_STATELESS_RESET_TOKENLEN + sizeof(noise)) {
        return 0;
    }
    id.datalen = ID_SIZE;
    for (size_t i = 0; i < ID_SIZE; i++) id.data[i] = (uint8_t)(number >> (56 - 8 * i));
    if (RAND_bytes(noise, sizeof(noise)) != 1 ||
        ngtcp2_crypto_generate_stateless_reset_token(token.data, secret, 32, &id) != 0) {
        return 0;
    }
    return ngtcp2_pkt_write_stateless_reset2(out, size, &token, noise, size - NGTCP2_STATELESS_RESET_TOKENLEN) ==
           (ngtcp2_ssize)size;
}

/* --------------------------------------------------------------------------------- Sockets */

/*
 * Has packets sent whole or not at all, and asks for room for this many bytes in both directions.
 * Gives 1 if the system takes several packets in one piece, else 0.
 */
int32_t lq_socket(int32_t fd, uint32_t is_v6, uint32_t room) {
    int size = (int)room;
    int can_join = 0;
    (void)is_v6;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
#ifdef __linux__
    {
        int whole = IP_PMTUDISC_PROBE;
        int on = 1;
        int segment = 0;
        socklen_t length = sizeof(segment);
        setsockopt(fd, IPPROTO_IP, IP_MTU_DISCOVER, &whole, sizeof(whole));
        if (is_v6) {
            whole = IPV6_PMTUDISC_PROBE;
            setsockopt(fd, IPPROTO_IPV6, IPV6_MTU_DISCOVER, &whole, sizeof(whole));
        }
        can_join = getsockopt(fd, IPPROTO_UDP, UDP_SEGMENT, &segment, &length) == 0 &&
                   setsockopt(fd, IPPROTO_UDP, UDP_GRO, &on, sizeof(on)) == 0;
    }
#endif
    return can_join;
}

/* Linux is told of an error of an earlier packet by the next call. It says nothing about others. */
static int is_passing(int error) {
    return error == EINTR || error == ECONNREFUSED || error == EHOSTUNREACH || error == ENETUNREACH || error == EHOSTDOWN ||
           error == ENETDOWN || error == ECONNRESET;
}

static int is_full(int error) { return error == EAGAIN || error == EWOULDBLOCK || error == ENOBUFS; }

/*
 * Takes packets, each into a part of the buffer of this size. Gives how many, 0 if there are none
 * now, or the negative number of the system's error.
 */
int32_t lq_receive(int32_t fd, uint8_t *buffer, size_t part, lq_packet *out, size_t most) {
#ifdef __linux__
    struct mmsghdr heads[MOST_AT_ONCE];
    struct iovec parts[MOST_AT_ONCE];
    address from[MOST_AT_ONCE];
    union {
        char bytes[CMSG_SPACE(sizeof(int))];
        struct cmsghdr aligned;
    } notes[MOST_AT_ONCE];
    int count;
    if (most > MOST_AT_ONCE) most = MOST_AT_ONCE;
    memset(heads, 0, most * sizeof(heads[0]));
    for (size_t i = 0; i < most; i++) {
        parts[i].iov_base = buffer + i * part;
        parts[i].iov_len = part;
        heads[i].msg_hdr.msg_iov = &parts[i];
        heads[i].msg_hdr.msg_iovlen = 1;
        heads[i].msg_hdr.msg_name = &from[i];
        heads[i].msg_hdr.msg_namelen = sizeof(from[i]);
        heads[i].msg_hdr.msg_control = notes[i].bytes;
        heads[i].msg_hdr.msg_controllen = sizeof(notes[i].bytes);
    }
    do count = recvmmsg(fd, heads, (unsigned int)most, MSG_DONTWAIT, NULL);
    while (count < 0 && is_passing(errno));
    if (count < 0) return is_full(errno) ? 0 : -errno;
    for (int i = 0; i < count; i++) {
        struct msghdr *head = &heads[i].msg_hdr;
        memset(&out[i], 0, sizeof(out[i]));
        out[i].start = (size_t)i * part;
        /* A longer one was cut off, and is nothing that this side asked for. */
        out[i].size = head->msg_flags & MSG_TRUNC ? 0 : heads[i].msg_len;
        out[i].segment = out[i].size;
        read_address(&out[i].place, &from[i].any);
        for (struct cmsghdr *note = CMSG_FIRSTHDR(head); note != NULL; note = CMSG_NXTHDR(head, note)) {
            if (note->cmsg_level == IPPROTO_UDP && note->cmsg_type == UDP_GRO) {
                int segment = 0;
                memcpy(&segment, CMSG_DATA(note), sizeof(segment));
                if (segment > 0) out[i].segment = (uint32_t)segment;
            }
        }
    }
    return count;
#else
    size_t count = 0;
    while (count < most) {
        address from;
        socklen_t length = sizeof(from);
        ssize_t size = recvfrom(fd, buffer + count * part, part, 0, &from.any, &length);
        if (size < 0) {
            if (is_passing(errno)) continue;
            if (is_full(errno) || count > 0) break;
            return -errno;
        }
        memset(&out[count], 0, sizeof(out[count]));
        out[count].start = count * part;
        out[count].size = (uint32_t)size;
        out[count].segment = (uint32_t)size;
        read_address(&out[count].place, &from.any);
        count++;
    }
    return (int32_t)count;
#endif
}

/* Where to send to. A socket of IPv6 wants addresses of IPv4 inside its own. */
static socklen_t write_target(address *out, const lq_place *place, uint32_t is_v6) {
    lq_place inside = *place;
    if (!is_v6 || place->is_v6) return write_address(out, place);
    memset(inside.ip, 0, sizeof(inside.ip));
    memset(inside.ip + 10, 0xff, 2);
    memcpy(inside.ip + 12, place->ip, 4);
    inside.is_v6 = 1;
    return write_address(out, &inside);
}

#ifdef __linux__
/* Sends each packet of several by itself. */
static void send_apart(int fd, const uint8_t *buffer, const lq_packet *packet, uint32_t is_v6) {
    address to;
    socklen_t length = write_target(&to, &packet->place, is_v6);
    for (size_t at = 0; at < packet->size; at += packet->segment) {
        size_t size = packet->size - at < packet->segment ? packet->size - at : packet->segment;
        if (sendto(fd, buffer + packet->start + at, size, MSG_DONTWAIT, &to.any, length) < 0 && is_full(errno)) return;
    }
}
#endif

/*
 * Sends what the packets of a buffer say. Gives how many were taken: fewer if the socket takes no
 * more now, so that it has to be asked again when it does. One that the system refuses counts as
 * sent, since packets may get lost anywhere. Only a system that can_join may be given one with
 * several segments.
 */
int32_t lq_send(int32_t fd, const uint8_t *buffer, const lq_packet *packets, size_t count, uint32_t is_v6) {
    size_t sent = 0;
#ifdef __linux__
    struct mmsghdr heads[MOST_AT_ONCE];
    struct iovec parts[MOST_AT_ONCE];
    address to[MOST_AT_ONCE];
    union {
        char bytes[CMSG_SPACE(sizeof(uint16_t))];
        struct cmsghdr aligned;
    } notes[MOST_AT_ONCE];
    if (count > MOST_AT_ONCE) count = MOST_AT_ONCE;
    memset(heads, 0, count * sizeof(heads[0]));
    memset(notes, 0, count * sizeof(notes[0]));
    for (size_t i = 0; i < count; i++) {
        struct msghdr *head = &heads[i].msg_hdr;
        parts[i].iov_base = (void *)(uintptr_t)(buffer + packets[i].start);
        parts[i].iov_len = packets[i].size;
        head->msg_iov = &parts[i];
        head->msg_iovlen = 1;
        head->msg_name = &to[i];
        head->msg_namelen = write_target(&to[i], &packets[i].place, is_v6);
        if (packets[i].segment > 0 && packets[i].segment < packets[i].size) {
            uint16_t segment = (uint16_t)packets[i].segment;
            struct cmsghdr *note;
            head->msg_control = notes[i].bytes;
            head->msg_controllen = sizeof(notes[i].bytes);
            note = CMSG_FIRSTHDR(head);
            note->cmsg_level = IPPROTO_UDP;
            note->cmsg_type = UDP_SEGMENT;
            note->cmsg_len = CMSG_LEN(sizeof(segment));
            memcpy(CMSG_DATA(note), &segment, sizeof(segment));
        }
    }
    while (sent < count) {
        int result = sendmmsg(fd, heads + sent, (unsigned int)(count - sent), MSG_DONTWAIT);
        if (result > 0) sent += (size_t)result;
        else if (is_full(errno)) break;
        else if (errno != EINTR) {
            /* Some drivers do not take several in one piece. */
            if (heads[sent].msg_hdr.msg_control != NULL) send_apart(fd, buffer, &packets[sent], is_v6);
            sent++;
        }
    }
#else
    while (sent < count) {
        address to;
        socklen_t length = write_target(&to, &packets[sent].place, is_v6);
        ssize_t result = sendto(fd, buffer + packets[sent].start, packets[sent].size, 0, &to.any, length);
        if (result < 0 && is_full(errno)) break;
        if (result >= 0 || errno != EINTR) sent++;
    }
#endif
    return (int32_t)sent;
}
