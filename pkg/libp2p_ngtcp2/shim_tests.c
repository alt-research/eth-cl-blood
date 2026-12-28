/*
 * Tests of shim.c alone, for a build with sanitizers: check_shim.sh runs them. They see what the
 * tests in Blood can't: memory that is used after it was freed or never freed, and calls of the
 * system and of the memory that fail.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <openssl/param_build.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

/* Every so many calls something fails, if that isn't 0. */
static unsigned long memory_left, random_left;

static int has_failed; /* One of them has. */

static int is_now(unsigned long *left) {
    if (*left == 0 || --*left > 0) return 0;
    has_failed = 1;
    return 1;
}

static void *test_malloc(size_t size) { return is_now(&memory_left) ? NULL : malloc(size); }
static void *test_calloc(size_t count, size_t size) { return is_now(&memory_left) ? NULL : calloc(count, size); }
static void *test_realloc(void *old, size_t size) { return is_now(&memory_left) ? NULL : realloc(old, size); }
static int test_random(unsigned char *out, int size) { return is_now(&random_left) ? 0 : RAND_bytes(out, size); }

/* What the system answers to the next calls that send or read: a count, or an error below zero. */
static int answers[8];
static int answers_left;
static size_t asked[8];
static int calls;

static int answer(size_t count) {
    int next;
    if (calls < 8) asked[calls] = count;
    calls++;
    if (answers_left == 0) return (int)count;
    next = answers[0];
    memmove(answers, answers + 1, sizeof(answers) - sizeof(answers[0]));
    answers_left--;
    if (next >= 0) return next;
    errno = -next;
    return -1;
}

static int test_sendmmsg(int fd, struct mmsghdr *heads, unsigned int count, int flags) {
    (void)fd;
    (void)heads;
    (void)flags;
    return answer(count);
}

static int test_recvmmsg(int fd, struct mmsghdr *heads, unsigned int count, int flags, struct timespec *wait) {
    int result = answer(count);
    (void)fd;
    (void)flags;
    (void)wait;
    for (int i = 0; i < result; i++) {
        struct sockaddr_in from = {.sin_family = AF_INET, .sin_port = htons(7)};
        memcpy(heads[i].msg_hdr.msg_name, &from, sizeof(from));
        heads[i].msg_hdr.msg_controllen = 0;
        heads[i].msg_len = 5;
        heads[i].msg_hdr.msg_flags = i == 1 ? MSG_TRUNC : 0;
    }
    return result;
}

static size_t apart_sizes[300];
static size_t apart;

static ssize_t test_sendto(int fd, const void *bytes, size_t size, int flags, const struct sockaddr *to, socklen_t length) {
    (void)fd;
    (void)bytes;
    (void)flags;
    (void)to;
    (void)length;
    if (apart < 300) apart_sizes[apart] = size;
    apart++;
    return (ssize_t)size;
}

#define malloc test_malloc
#define calloc test_calloc
#define realloc test_realloc
#define RAND_bytes test_random
#define sendmmsg test_sendmmsg
#define recvmmsg test_recvmmsg
#define sendto test_sendto
#include "shim.c"
#undef malloc
#undef calloc
#undef realloc
#undef RAND_bytes

static int failures;

#define CHECK(condition)                                               \
    do {                                                               \
        if (!(condition)) {                                            \
            printf("%s:%d: %s\n", __func__, __LINE__, #condition); \
            failures++;                                                \
        }                                                              \
    } while (0)

#define SECOND 1000000000ull

static const lq_place HERE = {{10, 0, 0, 1}, 9000, 0};
static const lq_place THERE = {{10, 0, 0, 2}, 9000, 0};
static const lq_settings SETTINGS = {262144, 1048576, 16, 10 * SECOND, 30 * SECOND, 5 * SECOND, 16777216, {7}};

/* A certificate for a key, which another key may have signed. */
static size_t certificate_of(EVP_PKEY *key, EVP_PKEY *signer, uint8_t *out) {
    X509 *made = X509_new();
    int size;
    ASN1_INTEGER_set(X509_get_serialNumber(made), 7);
    X509_gmtime_adj(X509_getm_notBefore(made), -1000);
    X509_gmtime_adj(X509_getm_notAfter(made), 1000);
    X509_set_pubkey(made, key);
    X509_sign(made, signer, EVP_sha256());
    size = i2d_X509(made, &out);
    X509_free(made);
    return (size_t)size;
}

typedef struct {
    EVP_PKEY *key;
    SSL_CTX *tls;
    connection *c;
    uint64_t opened, came, ended, gone, sum;
    uint8_t spares; /* It allows more on all streams together, but not on any one. */
} side;

static side new_side(uint32_t is_server) {
    side s = {0};
    uint8_t certificate[2048];
    s.key = lq_key_new();
    s.tls = lq_tls_new(s.key, certificate, certificate_of(s.key, s.key, certificate), is_server);
    return s;
}

static void free_side(side *s) {
    lq_free(s->c);
    lq_tls_free(s->tls);
    lq_key_free(s->key);
}

static uint64_t seed = 88172645463325252ull;

static uint64_t chance(uint64_t below) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (seed >> 11) % below;
}

/* Takes the events of a side as Blood does. */
static void look(side *s) {
    lq_event event;
    lq_facts facts;
    uint64_t name;
    if (s->c == NULL) return;
    while (lq_next(s->c, &event)) {
        if (event.kind == OPENED) s->opened++;
        if (event.kind == ENDED) s->ended++;
        if (event.kind == GONE) {
            s->gone++;
            lq_allow(s->c, 0, 0, 0, 1);
        }
        if (event.kind == DATA) {
            uint8_t *bytes = malloc(event.size);
            CHECK(lq_take(s->c, event.value, bytes, event.size) == 1);
            for (size_t i = 0; i < event.size; i++) s->sum += bytes[i];
            free(bytes);
            s->came += event.size;
            lq_allow(s->c, (int64_t)event.stream, s->spares ? 0 : event.size, event.size, 0);
        }
    }
    while (lq_name(s->c, &name)) {
    }
    lq_look(s->c, &facts);
}

/* Whether a side has said that it can't go on. */
static int has_ended;

/* Lets both sides exchange packets for some time. Of a thousand, so many get lost or have a byte
 * that is another one. */
static uint64_t talk(side *a, side *b, uint64_t now, uint64_t time, uint64_t lost, uint64_t changed) {
    static uint8_t out[65536];
    uint64_t end = now + time;
    while (now < end) {
        for (int turn = 0; turn < 2; turn++) {
            side *from = turn == 0 ? a : b;
            side *to = turn == 0 ? b : a;
            lq_place place;
            lq_facts facts;
            size_t written = 0;
            if (from->c == NULL) continue;
            lq_look(from->c, &facts);
            if (facts.due <= now && lq_wake(from->c, now) != GOES_ON) goto end;
            for (;;) {
                if (lq_write(from->c, out, sizeof(out), &place, &written, now) != GOES_ON) goto end;
                if (written == 0) break;
                lq_look(from->c, &facts);
                for (size_t at = 0; at < written; at += facts.segment) {
                    size_t size = written - at < facts.segment ? written - at : facts.segment;
                    if (chance(1000) < lost) continue;
                    if (chance(1000) < changed) out[at + chance(size)] ^= (uint8_t)(1 + chance(255));
                    if (to->c == NULL) to->c = lq_listen(to->tls, out + at, size, NULL, 0, &HERE, &SETTINGS, now);
                    if (to->c == NULL) {
                        has_ended = 1;
                        continue;
                    }
                    int32_t result = lq_read(to->c, out + at, size, turn == 0 ? &HERE : &THERE, now);
                    if (result == UNPROVED || result == DROPPED) {
                        lq_free(to->c);
                        to->c = NULL;
                    } else if (result != GOES_ON) {
                        look(to);
                        goto end;
                    }
                }
            }
            look(from);
        }
        now += 5000000;
    }
    return now;
end:
    has_ended = 1;
    return now;
}

static int choose_other(SSL *ssl, const uint8_t **out, uint8_t *size, const uint8_t *offered, unsigned int offered_size,
                        void *unused) {
    (void)ssl;
    (void)offered;
    (void)offered_size;
    (void)unused;
    *out = (const uint8_t *)"libp2x";
    *size = 6;
    return SSL_TLSEXT_ERR_OK;
}

/* The other side says that it speaks something for which nobody has asked. */
static void other_answer(void) {
    side a = new_side(0), b = new_side(1);
    lq_facts facts;
    SSL_CTX_set_alpn_select_cb(b.tls, choose_other, NULL);
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, SECOND);
    talk(&a, &b, SECOND, SECOND, 0, 0);
    lq_look(a.c, &facts);
    CHECK(!facts.is_libp2p);
    free_side(&a);
    free_side(&b);
}

static uint64_t push_all(connection *c, int64_t id, const uint8_t *bytes, size_t size) {
    int64_t taken = lq_push(c, id, bytes, size, 1);
    return taken < 0 ? 0 : (uint64_t)taken;
}

/* Two sides, streams in both directions, and the end. */
static void whole(uint64_t lost, uint64_t changed) {
    static uint8_t bytes[60000];
    side a = new_side(0), b = new_side(1);
    uint64_t now = SECOND, sum = 0;
    uint8_t first[8192];
    size_t size = 0;
    for (size_t i = 0; i < sizeof(bytes); i++) sum += bytes[i] = (uint8_t)chance(256);
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
    now = talk(&a, &b, now, 9 * SECOND, lost, changed);
    if (a.c != NULL && b.c != NULL && a.c->is_done && b.c->is_done) {
        CHECK(lq_certificate(a.c, first, sizeof(first), &size) == 1 && size > 200);
        CHECK(lq_certificate(b.c, first, sizeof(first), &size) == 1 && size > 200);
        {
            uint8_t *small = malloc(10);
            CHECK(lq_certificate(b.c, small, 10, &size) == 1 && size > 200);
            free(small);
        }
        for (int round = 0; round < 3; round++) {
            for (int i = 0; i < 10; i++) {
                int64_t id = lq_open(a.c);
                CHECK(id >= 0 && push_all(a.c, id, bytes, sizeof(bytes)) == sizeof(bytes));
                CHECK(lq_push(a.c, id, bytes, 1, 0) == -1);
                id = lq_open(b.c);
                CHECK(id >= 0 && push_all(b.c, id, bytes, sizeof(bytes)) == sizeof(bytes));
            }
            now = talk(&a, &b, now, 20 * SECOND, lost, 0);
            CHECK(a.came == 10u * (round + 1) * sizeof(bytes) && b.came == a.came);
            CHECK(a.sum == 10u * (round + 1) * sum && b.sum == a.sum);
            /* In the rounds before, the own streams were ended by the other side too. */
            CHECK(a.ended == 20u * round + 10 && b.ended == a.ended);
            /* Each ends what the other one has opened. */
            for (stream *s = a.c->streams; s != NULL;) {
                stream *next = s->next;
                if (!s->is_ending) lq_push(a.c, s->id, NULL, 0, 1);
                s = next;
            }
            for (stream *s = b.c->streams; s != NULL;) {
                stream *next = s->next;
                if (!s->is_ending) lq_push(b.c, s->id, NULL, 0, 1);
                s = next;
            }
            now = talk(&a, &b, now, 5 * SECOND, lost, 0);
            CHECK(a.c->streams == NULL && b.c->streams == NULL && a.gone == 20u * (round + 1));
        }
        /* Streams that are given up with bytes on their way, and calls for some that aren't there. */
        for (int i = 0; i < 6; i++) {
            int64_t id = lq_open(a.c);
            uint64_t room;
            push_all(a.c, id, bytes, sizeof(bytes));
            if (i % 2) now = talk(&a, &b, now, 6000000, lost, 0);
            lq_shut(a.c, id);
            lq_shut(a.c, id);
            CHECK(lq_push(a.c, id, bytes, 1, 0) == -1 && lq_waiting(a.c, id, &room) == 0);
            lq_shut(b.c, id);
        }
        lq_shut(a.c, 4000);
        lq_allow(a.c, 4000, 5, 0, 0);
        CHECK(lq_push(a.c, 4000, bytes, 1, 0) == -1);
        now = talk(&a, &b, now, 5 * SECOND, lost, 0);
        CHECK(a.c->streams == NULL && b.c->streams == NULL);
        {
            uint8_t last[1500];
            lq_place to;
            size = lq_close(a.c, 2, 3, last, sizeof(last), &to, now);
            CHECK(size > 0 && lq_read(b.c, last, size, &HERE, now) == LEFT);
            CHECK(b.c->why.error_code == 3 && lq_read(a.c, last, size, &THERE, now) == DROPPED);
            CHECK(lq_close(a.c, 2, 3, last, 100, &to, now) == 0);
        }
    } else {
        CHECK(lost + changed > 0);
    }
    free_side(&a);
    free_side(&b);
}

/* Somebody shows the certificate of another one, whose secret key they don't have. */
static void stolen_certificate(void) {
    side honest = new_side(0), owner = new_side(1), thief = new_side(1);
    uint8_t certificate[2048], public[200];
    size_t size = certificate_of(owner.key, owner.key, certificate), public_size = 0;
    BIGNUM *secret = NULL;
    OSSL_PARAM_BLD *build = OSSL_PARAM_BLD_new();
    OSSL_PARAM *parts;
    EVP_PKEY_CTX *context = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);
    EVP_PKEY *mixed = NULL;
    EVP_PKEY_get_octet_string_param(owner.key, OSSL_PKEY_PARAM_PUB_KEY, public, sizeof(public), &public_size);
    EVP_PKEY_get_bn_param(thief.key, OSSL_PKEY_PARAM_PRIV_KEY, &secret);
    OSSL_PARAM_BLD_push_utf8_string(build, OSSL_PKEY_PARAM_GROUP_NAME, "P-256", 0);
    OSSL_PARAM_BLD_push_octet_string(build, OSSL_PKEY_PARAM_PUB_KEY, public, public_size);
    OSSL_PARAM_BLD_push_BN(build, OSSL_PKEY_PARAM_PRIV_KEY, secret);
    parts = OSSL_PARAM_BLD_to_param(build);
    CHECK(EVP_PKEY_fromdata_init(context) == 1 && EVP_PKEY_fromdata(context, &mixed, EVP_PKEY_KEYPAIR, parts) == 1);
    lq_tls_free(thief.tls);
    thief.tls = lq_tls_new(mixed, certificate, size, 1);
    CHECK(thief.tls != NULL);
    /* The thief listens. */
    honest.c = lq_dial(honest.tls, &THERE, &SETTINGS, SECOND);
    talk(&honest, &thief, SECOND, SECOND, 0, 0);
    CHECK(!honest.c->is_done && honest.c->why.type == NGTCP2_CCERR_TYPE_TRANSPORT && honest.c->why.error_code == 0x133);
    lq_free(honest.c);
    lq_free(thief.c);
    honest.c = thief.c = NULL;
    /* The thief dials. */
    lq_tls_free(thief.tls);
    thief.tls = lq_tls_new(mixed, certificate, size, 0);
    thief.c = lq_dial(thief.tls, &THERE, &SETTINGS, SECOND);
    talk(&thief, &owner, SECOND, SECOND, 0, 0);
    CHECK(owner.c != NULL && !owner.c->is_done && owner.c->why.error_code == 0x133);
    /* A key that isn't the certificate's is refused here. */
    CHECK(lq_tls_new(honest.key, certificate, size, 0) == NULL && lq_tls_new(owner.key, certificate, size - 1, 0) == NULL);
    BN_free(secret);
    OSSL_PARAM_free(parts);
    OSSL_PARAM_BLD_free(build);
    EVP_PKEY_CTX_free(context);
    EVP_PKEY_free(mixed);
    free_side(&honest);
    free_side(&owner);
    free_side(&thief);
}

/* A connection uses new keys after some time, which either side may ask for. The next ones are
 * ready once some packets came with those before. */
static void new_keys(void) {
    side a = new_side(0), b = new_side(1);
    static uint8_t bytes[5000];
    uint64_t now = SECOND;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
    now = talk(&a, &b, now, SECOND, 0, 0);
    for (int i = 0; i < 4; i++) {
        CHECK(ngtcp2_conn_initiate_key_update((i % 2 ? a.c : b.c)->quic, now) == 0);
        push_all(a.c, lq_open(a.c), bytes, sizeof(bytes));
        now = talk(&a, &b, now, 12 * SECOND, 0, 0);
        CHECK(b.came == (i + 1u) * sizeof(bytes));
        /* What the other side has got is kept no longer. */
        for (stream *s = a.c->streams; s != NULL; s = s->next) CHECK(s->first == NULL && s->last == NULL);
    }
    free_side(&a);
    free_side(&b);
}

/* Several streams at once, and how much of them is written when. */
static void turns(void) {
    static uint8_t bytes[2 * MOST_AHEAD], out[65536];
    side a = new_side(0), b = new_side(1);
    uint64_t now = SECOND, room = 0;
    int64_t first, second;
    lq_place place;
    lq_facts facts;
    size_t written;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
    now = talk(&a, &b, now, SECOND, 0, 0);
    /* Little of many streams goes into one packet. */
    for (int i = 0; i < 10; i++) push_all(a.c, lq_open(a.c), bytes, 20);
    CHECK(lq_write(a.c, out, 100, &place, &written, now) == GOES_ON && written == 0);
    CHECK(lq_write(a.c, out, sizeof(out), &place, &written, now) == GOES_ON && written > 200 && written < 500);
    CHECK(lq_read(b.c, out, written, &HERE, now) == GOES_ON);
    look(&b);
    CHECK(b.came == 200 && b.ended == 10);
    /* No more is kept than some, and then the end isn't there yet. */
    first = lq_open(a.c);
    CHECK(lq_push(a.c, first, bytes, sizeof(bytes), 1) == MOST_AHEAD && lq_push(a.c, first, bytes, 5, 1) == 0);
    CHECK(lq_waiting(a.c, first, &room) == MOST_AHEAD && room == SETTINGS.stream_window);
    now = talk(&a, &b, now, SECOND, 0, 0);
    CHECK(b.came == 200 + MOST_AHEAD && b.ended == 10 && lq_push(a.c, first, bytes, MOST_AHEAD, 0) == MOST_AHEAD);
    now = talk(&a, &b, now, SECOND, 0, 0);
    /* Two streams with much to say take turns. Not all goes at once, though it might. */
    second = lq_open(a.c);
    lq_push(a.c, first, bytes, MOST_AHEAD, 0);
    lq_push(a.c, second, bytes, MOST_AHEAD, 0);
    CHECK(lq_write(a.c, out, sizeof(out), &place, &written, now) == GOES_ON && written > 5000);
    CHECK(lq_waiting(a.c, first, &room) < MOST_AHEAD - 2000 && lq_waiting(a.c, second, &room) < MOST_AHEAD - 2000);
    CHECK(lq_write(a.c, out, sizeof(out), &place, &written, now) == GOES_ON && written == 0);
    lq_look(a.c, &facts);
    CHECK(facts.due > now && facts.due < now + SECOND / 100);
    now = talk(&a, &b, now, SECOND, 0, 0);
    /* The other side wants no more of one, which this side knows as soon as it is told. */
    lq_shut(b.c, second);
    CHECK(lq_write(b.c, out, sizeof(out), &place, &written, now) == GOES_ON && written > 0);
    CHECK(lq_read(a.c, out, written, &THERE, now) == GOES_ON && lq_push(a.c, second, bytes, 1, 0) == -1);
    CHECK(lq_push(a.c, first, bytes, 1, 0) == 1);
    /* Bytes that no event has. */
    CHECK(lq_take(a.c, 0, out, sizeof(out)) == 0 && lq_take(a.c, 1ull << 40, out, 1) == 0);
    free_side(&a);
    free_side(&b);
}

/* All streams together have more to send than the other side takes, and go on once it takes more. */
static void all_full(void) {
    static uint8_t bytes[MOST_AHEAD];
    side a = new_side(0), b = new_side(1);
    lq_settings small = SETTINGS;
    small.window = 100000;
    a.spares = 1;
    a.c = lq_dial(a.tls, &THERE, &small, SECOND);
    talk(&a, &b, SECOND, SECOND, 0, 0);
    for (int i = 0; i < 2; i++) CHECK(push_all(b.c, lq_open(b.c), bytes, sizeof(bytes)) == sizeof(bytes));
    talk(&a, &b, 2 * SECOND, SECOND, 0, 0);
    CHECK(a.came == 2 * sizeof(bytes) && a.ended == 2);
    free_side(&a);
    free_side(&b);
}

/* Much comes at once when a gap closes, and the room for that isn't kept. */
static void after_gaps(void) {
    static uint8_t bytes[1000000], out[1000000];
    side a = new_side(0);
    lq_event event;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, SECOND);
    for (size_t size = 1000; size <= sizeof(bytes); size *= 10) {
        CHECK(add_data(a.c, 0, bytes, size) == 0);
        CHECK(lq_next(a.c, &event) == 1 && event.size == size && lq_take(a.c, event.value, out, size) == 1);
        CHECK(lq_next(a.c, &event) == 0 && a.c->bytes_room <= 131072);
    }
    free_side(&a);
}

/* The other side takes another name for this one and gives the old one back, as it may at any time. */
static void other_names(void) {
    static uint8_t bytes[1000];
    side a = new_side(0), b = new_side(1);
    uint64_t now, first, name;
    int32_t kind;
    int is_back = 0, is_new = 0;
    ngtcp2_path path;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, SECOND);
    now = talk(&a, &b, SECOND, SECOND, 0, 0);
    first = b.c->names[0];
    /* ngtcp2 does this only for a side that moves, which the other one has asked it not to do. */
    ((ngtcp2_transport_params *)(uintptr_t)ngtcp2_conn_get_remote_transport_params(a.c->quic))->disable_active_migration = 0;
    a.c->local.v4.sin_port = htons(5);
    path = path_of(a.c);
    CHECK(ngtcp2_conn_initiate_immediate_migration(a.c->quic, &path, now) == 0);
    for (int i = 0; i < 20; i++) {
        static uint8_t out[65536];
        lq_place place;
        size_t written;
        now += SECOND / 20;
        if (i == 0) push_all(a.c, lq_open(a.c), bytes, sizeof(bytes));
        CHECK(lq_wake(a.c, now) == GOES_ON && lq_write(a.c, out, sizeof(out), &place, &written, now) == GOES_ON);
        if (written > 0) CHECK(lq_read(b.c, out, written, &HERE, now) == GOES_ON);
        CHECK(lq_wake(b.c, now) == GOES_ON && lq_write(b.c, out, sizeof(out), &place, &written, now) == GOES_ON);
        if (written > 0) CHECK(lq_read(a.c, out, written, &THERE, now) == GOES_ON);
        while ((kind = lq_name(b.c, &name)) != 0) {
            if (kind == 2 && name == first) is_back = 1;
            if (kind == 1) is_new = 1;
        }
    }
    look(&b);
    CHECK(is_back && is_new && b.came == sizeof(bytes));
    free_side(&a);
    free_side(&b);
}

/* Lists of protocols that somebody offers. OpenSSL has checked before that the sizes fit. */
static void offers(void) {
    static const struct {
        const char *bytes;
        unsigned int size;
        int has_ours;
    } list[] = {
        {"\6libp2p", 7, 1},          {"\2h3\6libp2p", 10, 1}, {"\2h3", 3, 0}, {"\7libp2p2", 8, 0}, {"\5libp2", 6, 0},
        {"\6libp2q\6libp2p", 14, 1}, {"", 0, 0},
    };
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        /* A copy of the exact size, so that a look behind its end is noticed. */
        uint8_t *offered = malloc(list[i].size + (list[i].size == 0)), size = 0;
        const uint8_t *chosen = NULL;
        memcpy(offered, list[i].bytes, list[i].size);
        if (list[i].has_ours) {
            CHECK(choose_protocol(NULL, &chosen, &size, offered, list[i].size, NULL) == SSL_TLSEXT_ERR_OK);
            CHECK(size == 6 && memcmp(chosen, "libp2p", 6) == 0);
        } else {
            CHECK(choose_protocol(NULL, &chosen, &size, offered, list[i].size, NULL) == SSL_TLSEXT_ERR_ALERT_FATAL);
        }
        free(offered);
    }
}

/* The clock was set back between two calls. */
static void time_goes_back(void) {
    static uint8_t out[65536];
    side a = new_side(0), b = new_side(1);
    lq_place place;
    size_t written;
    uint64_t now = talk(&a, &b, SECOND, SECOND, 0, 0);
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
    now = talk(&a, &b, now, SECOND, 0, 0);
    push_all(a.c, lq_open(a.c), out, 1000);
    CHECK(lq_write(a.c, out, sizeof(out), &place, &written, now - SECOND) == GOES_ON && written > 1000);
    CHECK(lq_read(b.c, out, written, &HERE, 0) == GOES_ON && lq_wake(b.c, 5) == GOES_ON);
    look(&b);
    CHECK(b.came == 1000 && lq_close(b.c, 2, 0, out, sizeof(out), &place, 0) > 0);
    free_side(&a);
    free_side(&b);
}

/* Bytes that nobody made, in the place of packets, tokens, keys and signatures. */
static void noise(void) {
    static uint8_t bytes[2000], out[2000];
    side a = new_side(0), b = new_side(1);
    uint64_t now = SECOND;
    lq_place place;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
    now = talk(&a, &b, now, SECOND, 0, 0);
    for (int i = 0; i < 20000; i++) {
        size_t size = chance(sizeof(bytes) + 1);
        size_t first = chance(21), second = chance(21);
        connection *c;
        for (size_t at = 0; at < size; at++) bytes[at] = (uint8_t)chance(256);
        if (i % 2 && size > 60) {
            /* What looks like a first packet, with names and a token of any size. */
            memcpy(bytes, "\xc0\0\0\0\1", 5);
            bytes[5] = (uint8_t)first;
            bytes[6 + first] = (uint8_t)second;
            bytes[7 + first + second] = (uint8_t)chance(64);
            if (bytes[7 + first + second] > 0) bytes[8 + first + second] = NGTCP2_CRYPTO_TOKEN_MAGIC_RETRY2;
        }
        CHECK(lq_token(bytes, &HERE, bytes, size, out, SECOND, now) <= 0);
        c = lq_listen(b.tls, bytes, size, bytes, chance(30), &HERE, &SETTINGS, now);
        if (c != NULL) {
            CHECK(lq_read(c, bytes, size, &HERE, now) != GOES_ON || !c->is_done);
            lq_free(c);
        }
        if (size > 9) memcpy(bytes + 1, a.c->names, 8);
        CHECK(lq_read(a.c, bytes, size, &THERE, now) == GOES_ON);
        CHECK(lq_verify(chance(6), 256u << chance(3), bytes, size / 2, bytes, 10, bytes + size / 2, size - size / 2) == 0);
        if (i % 100 == 0) {
            CHECK(lq_retry(bytes, &HERE, 1, bytes, first, bytes, second, out, chance(300), now) <= 300);
            lq_forget(bytes, now, out, chance(100));
        }
    }
    for (int i = 0; i < 50; i++) {
        /* What ngtcp2 itself would send if it said nothing sensible to say. */
        lq_close(b.c, (uint32_t)chance(3), chance(1000), out, sizeof(out), &place, now);
    }
    CHECK(lq_retry(bytes, &HERE, 1, bytes, 21, bytes, 8, out, sizeof(out), now) == 0);
    free_side(&a);
    free_side(&b);
}

/* Memory or random numbers that aren't there: the connection ends, and nothing is lost or used
 * twice. */
static void nothing_left(unsigned long *left) {
    for (unsigned long at = 1; at < 400; at += at < 60 ? 1 : 7) {
        static uint8_t bytes[60000];
        side a = new_side(0), b = new_side(1);
        uint64_t now = SECOND;
        has_failed = has_ended = 0;
        *left = at;
        a.c = lq_dial(a.tls, &THERE, &SETTINGS, now);
        if (a.c != NULL) now = talk(&a, &b, now, SECOND / 2, 0, 0);
        for (int i = 0; i < 5 && a.c != NULL && a.c->is_done && b.c != NULL; i++) {
            int64_t id = lq_open(a.c);
            if (id >= 0) push_all(a.c, id, bytes, sizeof(bytes));
            now = talk(&a, &b, now, SECOND / 20, 0, 0);
        }
        *left = 0;
        /* Without memory it may also go on. */
        CHECK(left == &memory_left || !has_failed || a.c == NULL || has_ended);
        free_side(&a);
        free_side(&b);
    }
}

static void tokens(void) {
    uint8_t secret[32] = {1}, name[20] = {9, 9, 9, 9, 9, 9, 9, 9}, retry[300], out[100];
    side a = new_side(0);
    static uint8_t packet[65536];
    lq_place place;
    lq_facts facts;
    size_t written = 0, size;
    a.c = lq_dial(a.tls, &THERE, &SETTINGS, SECOND);
    lq_write(a.c, packet, sizeof(packet), &place, &written, SECOND);
    CHECK(written >= 1200 && lq_token(secret, &HERE, packet, 1200, out, SECOND, SECOND) == 0);
    memcpy(name, packet + 6, packet[5]);
    size = lq_retry(secret, &HERE, 1, packet + 7 + packet[5], packet[6 + packet[5]], name, packet[5], retry, sizeof(retry), SECOND);
    CHECK(size > 0 && lq_read(a.c, retry, size, &THERE, SECOND) == GOES_ON);
    lq_write(a.c, packet, sizeof(packet), &place, &written, SECOND);
    lq_look(a.c, &facts);
    CHECK(lq_token(secret, &HERE, packet, facts.segment, out, SECOND, SECOND + 5) == 16 && memcmp(out, name, 16) == 0);
    CHECK(lq_token(secret, &THERE, packet, facts.segment, out, SECOND, SECOND + 5) == -1);
    CHECK(lq_token(secret, &HERE, packet, facts.segment, out, SECOND, 3 * SECOND) == -1);
    secret[0]++;
    CHECK(lq_token(secret, &HERE, packet, facts.segment, out, SECOND, SECOND + 5) == -1);
    /* No answer is better than one that can be guessed. */
    random_left = 1;
    CHECK(lq_retry(secret, &HERE, 1, packet, 8, name, 16, retry, sizeof(retry), SECOND) == 0);
    random_left = 1;
    CHECK(lq_forget(secret, 5, out, 40) == 0 && lq_forget(secret, 5, out, 40) == 1);
    CHECK(lq_forget(secret, 5, out, 20) == 0 && lq_forget(secret, 5, out, 81) == 0);
    free_side(&a);
}

/* Signs a text as OpenSSL would for a certificate. */
static size_t sign(EVP_PKEY *key, const EVP_MD *digest, int salt, const uint8_t *text, size_t size, uint8_t *out) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    EVP_PKEY_CTX *details = NULL;
    size_t length = 512;
    CHECK(EVP_DigestSignInit(context, &details, digest, NULL, key) == 1);
    if (salt > 0) {
        EVP_PKEY_CTX_set_rsa_padding(details, RSA_PKCS1_PSS_PADDING);
        EVP_PKEY_CTX_set_rsa_pss_saltlen(details, salt);
    }
    CHECK(EVP_DigestSign(context, out, &length, text, size) == 1);
    EVP_MD_CTX_free(context);
    return length;
}

static void signatures(void) {
    static const uint8_t text[100] = {1, 2, 3};
    EVP_PKEY *strong = EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)2048);
    EVP_PKEY *weak = EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)1024);
    EVP_PKEY *curve = lq_key_new(), *edwards = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
    uint8_t key[600], signature[512], *at = key;
    size_t key_size = (size_t)i2d_PUBKEY(strong, &at), size;
    key[key_size] = 0;
    size = sign(strong, EVP_sha256(), 0, text, 100, signature);
    CHECK(lq_verify(3, 256, key, key_size, text, 100, signature, size) == 1);
    CHECK(lq_verify(3, 256, key, key_size, text, 99, signature, size) == 0);
    CHECK(lq_verify(3, 384, key, key_size, text, 100, signature, size) == 0);
    CHECK(lq_verify(4, 256, key, key_size, text, 100, signature, size) == 0);
    /* Something behind the key, and a hash that nobody named. */
    CHECK(lq_verify(3, 256, key, key_size + 1, text, 100, signature, size) == 0);
    CHECK(lq_verify(3, 0, key, key_size, text, 100, signature, size) == 0);
    size = sign(strong, EVP_sha256(), 32, text, 100, signature);
    CHECK(lq_verify(4, 256, key, key_size, text, 100, signature, size) == 1);
    CHECK(lq_verify(3, 256, key, key_size, text, 100, signature, size) == 0);
    size = sign(strong, EVP_sha256(), 20, text, 100, signature);
    CHECK(lq_verify(4, 256, key, key_size, text, 100, signature, size) == 0);
    at = key;
    key_size = (size_t)i2d_PUBKEY(weak, &at);
    size = sign(weak, EVP_sha256(), 0, text, 100, signature);
    CHECK(lq_verify(3, 256, key, key_size, text, 100, signature, size) == 0);
    at = key;
    key_size = (size_t)i2d_PUBKEY(curve, &at);
    size = sign(curve, EVP_sha256(), 0, text, 100, signature);
    CHECK(lq_verify(1, 256, key, key_size, text, 100, signature, size) == 1);
    CHECK(lq_verify(1, 0, key, key_size, text, 100, signature, size) == 0);
    CHECK(lq_verify(3, 256, key, key_size, text, 100, signature, size) == 0);
    at = key;
    key_size = (size_t)i2d_PUBKEY(edwards, &at);
    size = sign(edwards, NULL, 0, text, 100, signature);
    CHECK(lq_verify(2, 0, key, key_size, text, 100, signature, size) == 1);
    CHECK(lq_verify(2, 256, key, key_size, text, 100, signature, size) == 0);
    EVP_PKEY_free(strong);
    EVP_PKEY_free(weak);
    EVP_PKEY_free(curve);
    EVP_PKEY_free(edwards);
}

/* More bytes at once than there is room for twice. */
static void much_data(void) {
    static uint8_t bytes[60000];
    connection c = {0};
    CHECK(add_data(&c, 4, bytes, 3000) == 0 && add_data(&c, 4, bytes, sizeof(bytes)) == 0);
    CHECK(c.events_size == 1 && c.events[0].size == 63000 && c.bytes_size == 63000 && c.bytes_room >= 63000);
    free(c.events);
    free(c.bytes);
}

static void addresses(void) {
    lq_place v4 = {{192, 0, 2, 1}, 443, 0}, v6 = {{0x20, 1, 0xd, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 1, 1}, back;
    address raw;
    CHECK(write_address(&raw, &v4) == sizeof(struct sockaddr_in) && raw.v4.sin_port == htons(443));
    read_address(&back, &raw.any);
    CHECK(memcmp(&back, &v4, sizeof(back)) == 0);
    CHECK(write_address(&raw, &v6) == sizeof(struct sockaddr_in6));
    read_address(&back, &raw.any);
    CHECK(memcmp(&back, &v6, sizeof(back)) == 0);
    /* A socket for both families has addresses of IPv4 inside those of IPv6. */
    CHECK(write_target(&raw, &v4, 1) == sizeof(struct sockaddr_in6) && IN6_IS_ADDR_V4MAPPED(&raw.v6.sin6_addr));
    read_address(&back, &raw.any);
    CHECK(memcmp(&back, &v4, sizeof(back)) == 0);
    CHECK(write_target(&raw, &v6, 1) == sizeof(struct sockaddr_in6) && write_target(&raw, &v4, 0) == sizeof(struct sockaddr_in));
}

/* Sets what the system answers. */
static void will_answer(int first, int second, int third) {
    answers[0] = first;
    answers[1] = second;
    answers[2] = third;
    answers_left = 3;
    calls = 0;
    apart = 0;
}

static void sockets(void) {
    static uint8_t buffer[70000];
    lq_packet packets[70], got[70];
    for (size_t i = 0; i < 70; i++) packets[i] = (lq_packet){.start = i, .size = 1000, .segment = 300, .place = HERE};
    /* Some are taken, then the socket is full. */
    will_answer(3, 2, -EAGAIN);
    CHECK(lq_send(1, buffer, packets, 10, 0) == 5 && calls == 3 && asked[1] == 7 && asked[2] == 5);
    will_answer(-ENOBUFS, 0, 0);
    CHECK(lq_send(1, buffer, packets, 10, 0) == 0 && calls == 1);
    /* An interruption changes nothing, and what can't be sent in one piece is sent in several. */
    will_answer(-EINTR, -EIO, 9);
    CHECK(lq_send(1, buffer, packets, 10, 0) == 10 && apart == 4 && apart_sizes[0] == 300 && apart_sizes[3] == 100);
    CHECK(asked[2] == 9);
    /* One that can't be sent is lost. */
    packets[0].segment = 1000;
    will_answer(-EPERM, 9, 0);
    CHECK(lq_send(1, buffer, packets, 10, 0) == 10 && apart == 0);
    answers_left = calls = 0;
    CHECK(lq_send(1, buffer, packets, 70, 0) == MOST_AT_ONCE && lq_send(1, buffer, packets, 0, 0) == 0);

    will_answer(-ECONNREFUSED, -EINTR, 3);
    CHECK(lq_receive(1, buffer, 1000, got, 70) == 3 && asked[2] == MOST_AT_ONCE);
    CHECK(got[0].size == 5 && got[1].size == 0 && got[2].start == 2000 && got[2].segment == 5 && got[2].place.port == 7);
    will_answer(-EAGAIN, -EBADF, 0);
    CHECK(lq_receive(1, buffer, 1000, got, 70) == 0 && lq_receive(1, buffer, 1000, got, 70) == -EBADF);
    answers_left = 0;
}

/* What a socket is asked for, as far as the system has it. */
static void options(void) {
    int v4 = socket(AF_INET, SOCK_DGRAM, 0), v6 = socket(AF_INET6, SOCK_DGRAM, 0), value = -1;
    socklen_t size = sizeof(value);
    if (v4 >= 0) {
        lq_socket(v4, 0, 4096);
        CHECK(getsockopt(v4, IPPROTO_IP, IP_MTU_DISCOVER, &value, &size) == 0 && value == IP_PMTUDISC_PROBE);
        close(v4);
    }
    if (v6 >= 0) {
        lq_socket(v6, 1, 4096);
        CHECK(getsockopt(v6, IPPROTO_IP, IP_MTU_DISCOVER, &value, &size) == 0 && value == IP_PMTUDISC_PROBE);
        CHECK(getsockopt(v6, IPPROTO_IPV6, IPV6_MTU_DISCOVER, &value, &size) == 0 && value == IPV6_PMTUDISC_PROBE);
        close(v6);
    }
}

int main(void) {
    whole(0, 0);
    for (int i = 0; i < 5; i++) {
        whole(50, 0);
        whole(20, 60);
    }
    printf("connections\n");
    stolen_certificate();
    new_keys();
    time_goes_back();
    turns();
    all_full();
    after_gaps();
    other_names();
    offers();
    other_answer();
    noise();
    printf("noise\n");
    nothing_left(&memory_left);
    nothing_left(&random_left);
    printf("nothing left\n");
    tokens();
    signatures();
    much_data();
    addresses();
    sockets();
    options();
    printf(failures == 0 ? "all is well\n" : "%d failures\n", failures);
    return failures != 0;
}
