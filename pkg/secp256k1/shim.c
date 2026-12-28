/* What libsecp256k1 offers only to C: its shared context, which is a variable, and a key agreement
 * with a function that is given the point. The declarations are those of the headers of v0.8.0. */
#include <string.h>

typedef struct secp256k1_context_struct secp256k1_context;
typedef struct secp256k1_pubkey {
    unsigned char data[64];
} secp256k1_pubkey;
typedef int (*secp256k1_ecdh_hash_function)(
    unsigned char *output, const unsigned char *x32, const unsigned char *y32, void *data);

extern const secp256k1_context *const secp256k1_context_static;
extern int secp256k1_ecdh(
    const secp256k1_context *ctx, unsigned char *output, const secp256k1_pubkey *pubkey,
    const unsigned char *seckey, secp256k1_ecdh_hash_function hashfp, void *data);

/* Both hand out the point as it is. They have no branch, and read no place, that depends on it. */
static int as_compressed(
    unsigned char *output, const unsigned char *x32, const unsigned char *y32, void *data) {
    (void)data;
    output[0] = (unsigned char)(2 | (y32[31] & 1));
    memcpy(output + 1, x32, 32);
    return 1;
}

static int as_x(
    unsigned char *output, const unsigned char *x32, const unsigned char *y32, void *data) {
    (void)y32;
    (void)data;
    memcpy(output, x32, 32);
    return 1;
}

const secp256k1_context *secp256k1_shim_context(void) {
    return secp256k1_context_static;
}

int secp256k1_shim_shared_point(
    const secp256k1_context *ctx, unsigned char *out33, const unsigned char *pubkey64,
    const unsigned char *seckey32) {
    secp256k1_pubkey pubkey;
    memcpy(pubkey.data, pubkey64, sizeof(pubkey.data));
    return secp256k1_ecdh(ctx, out33, &pubkey, seckey32, as_compressed, NULL);
}

int secp256k1_shim_shared_x(
    const secp256k1_context *ctx, unsigned char *out32, const unsigned char *pubkey64,
    const unsigned char *seckey32) {
    secp256k1_pubkey pubkey;
    memcpy(pubkey.data, pubkey64, sizeof(pubkey.data));
    return secp256k1_ecdh(ctx, out32, &pubkey, seckey32, as_x, NULL);
}
