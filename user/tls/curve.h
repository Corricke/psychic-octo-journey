#ifndef TLS_CURVE_H
#define TLS_CURVE_H

#include <stddef.h>
#include <stdint.h>
#include "hash.h"
#include "number.h"

/*
 * What two who have never met need to agree on a key that nobody else knows
 * (X25519 of RFC 7748, and ECDH on P-256 and P-384 of SP 800-186), and to
 * check a signature (ECDSA of FIPS 186-5, RSA of RFC 8017).
 *
 * All of it takes long. So it is begun, and then somebody calls a step as long
 * as that returns CRYPTO_BUSY. One takes about a millisecond at most.
 */
#define CRYPTO_BUSY 2

/* The numbers that they have in TLS. */
#define GROUP_P256   0x0017
#define GROUP_P384   0x0018
#define GROUP_X25519 0x001D

/* What is kept from one step to the next. Only curve.c looks inside. */

struct point {                  /* (x / z, y / z), or z = 0: at infinity */
    uint32_t x[WORDS_CURVE], y[WORDS_CURVE], z[WORDS_CURVE];
};

struct multiply {               /* one point so many times, and another */
    int left;                   /* bits */
    uint32_t times[2][WORDS_CURVE];
    struct point table[4];      /* none of them, one, the other, both */
    struct point sum;
};

struct ladder {                 /* X25519: the names are those of RFC 7748 */
    int left;
    uint32_t swap;
    uint32_t k[8], x1[8], x2[8], z2[8], x3[8], z3[8];
};

struct invert {
    int left;
    uint32_t x[WORDS_CURVE], r[WORDS_CURVE];
};

struct power {                  /* RSA */
    struct modulus modulus;     /* with m and square from here */
    int bits, squares, left;    /* of the modulus; to do; of the exponent */
    uint32_t exponent;
    uint32_t m[WORDS_RSA], square[WORDS_RSA];
    uint32_t x[WORDS_RSA], r[WORDS_RSA], t[WORDS_RSA];
};

/* ---- a key for two ------------------------------------------------------ */

#define PUBLIC_MAX 97           /* of P-384: 4, x and y */
#define SECRET_MAX 48

struct exchange {
    int group;
    int ours_size;              /* 32, 65 or 97 */
    int secret_size;            /* 32, 32 or 48 */
    unsigned char ours[PUBLIC_MAX];     /* our public value, as TLS sends it */
    unsigned char secret[SECRET_MAX];   /* what both of us know at the end */

    int state;
    int with_theirs;            /* now it's for the secret, not for ours */
    unsigned char key[SECRET_MAX];      /* what only we know */
    union {
        struct multiply multiply;
        struct ladder ladder;
    } work;
    struct invert invert;
};

/* Make a key of our own from random numbers. When exchange_step has returned 1,
 * e->ours is there. */
void exchange_begin(struct exchange *e, int group);

/* The other side's public value. Returns 0 if it isn't one: the wrong size or
 * form, or no point of the curve. Otherwise 1, and then the same steps lead to
 * e->secret. It can be used again with another one. */
int exchange_with(struct exchange *e, const unsigned char *theirs, size_t n);

/* CRYPTO_BUSY, 1 when it is done, or 0 if the other's value was one that
 * leads to the same secret with everybody (X25519). */
int exchange_step(struct exchange *e);

/* Whoever has a struct exchange wipes all of it at the end. */

/* The same as exchange_begin with a key that is known: only for tests. */
void exchange_begin_with(struct exchange *e, int group,
                         const unsigned char *key);

/* n bytes that nobody can guess. (In a file of its own, random.c, so that
 * something else can stand in for it where there is no OctoOS.) */
void random_bytes(void *out, size_t n);

/* ---- signatures --------------------------------------------------------- */

#define RSA_MIN  256            /* bytes: 2048 bits, */
#define RSA_MAX  512            /* and 4096 */

#define PADDING_PKCS1 1         /* RSASSA-PKCS1-v1_5 */
#define PADDING_PSS   2         /* RSASSA-PSS: the same hash for MGF1, and a
                                 * salt as long as the hash */

struct check {                  /* it can't be copied or moved */
    int state;
    int group;
    int digest_kind, padding;
    unsigned char digest[HASH_MAX];
    union {
        struct {
            uint32_t r[WORDS_CURVE];
            struct multiply multiply;
            struct invert invert;
        } ecdsa;
        struct power rsa;
    } work;
};

/* Begin to check a signature. Everything is copied: what these get may go away
 * at once. If something can't be right (its size or form, a point that isn't on
 * the curve, a modulus that is even) that is what the first step says.
 *
 * public: 4, x and y, as in a certificate; others aren't accepted.
 * signature: SEQUENCE { r INTEGER, s INTEGER } in strict DER. */
void check_ecdsa(struct check *k, int group,
                 const unsigned char *public, size_t public_size,
                 const unsigned char *digest, size_t digest_size,
                 const unsigned char *signature, size_t size);

/* modulus: from 2048 to 4096 bits, the highest byte first; zeros in front of
 * it, as in a certificate, don't matter. The exponent is odd and at least 3.
 * (One of more than 32 bits is for the caller to refuse.) digest_kind: HASH_256
 * and so on, which is also its size. The signature has as many bytes as the
 * modulus, no less. */
void check_rsa(struct check *k, const unsigned char *modulus,
               size_t modulus_size, uint32_t exponent, int digest_kind,
               const unsigned char *digest, int padding,
               const unsigned char *signature, size_t size);

/* CRYPTO_BUSY, 1: the signature is right, or 0: it isn't. */
int check_step(struct check *k);

#endif
