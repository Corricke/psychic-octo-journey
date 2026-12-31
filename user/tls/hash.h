#ifndef TLS_HASH_H
#define TLS_HASH_H

#include <stddef.h>
#include <stdint.h>

/*
 * SHA-256, SHA-384 and SHA-512 (FIPS 180-4), and what TLS makes of them: HMAC
 * (RFC 2104), HKDF (RFC 5869, RFC 8446 7.1) and the PRF of TLS 1.2 (RFC 5246
 * 5). How long they take depends on the sizes only.
 */

/* Which one: the number is the size of its result in bytes. */
#define HASH_256 32
#define HASH_384 48
#define HASH_512 64
#define HASH_MAX 64             /* room for the result of any of them */

/* A hash that is being made. It can be copied (with =) to find out what it is
 * so far, and then go on. */
struct hash {
    int which;
    uint32_t waiting;           /* bytes in block */
    uint64_t total;             /* bytes, with those */
    union {
        uint32_t w[8];
        uint64_t d[8];
    } state;
    union {
        unsigned char bytes[128];
        uint32_t w[16];
        uint64_t d[16];
    } block;
};

void hash_begin(struct hash *h, int which);
void hash_add(struct hash *h, const void *bytes, size_t n);
/* Writes hash_size(which) bytes. Then h is of no use, and has been wiped. */
void hash_end(struct hash *h, unsigned char *out);

static inline int hash_size(int which) { return which; }

/* The two that write hash_size(which) bytes: these may be written over what the
 * function gets. */
void hmac(int which, const void *key, size_t key_size,
          const void *text, size_t n, unsigned char *out);

/* The salt may have 0 bytes: that is the same as zeros. */
void hkdf_extract(int which, const void *salt, size_t salt_size,
                  const void *key, size_t key_size, unsigned char *out);

/* For n bytes, at most 255 times as many as a hash has. In this and the next,
 * the secret is as long as a hash, and may only be the place for the result if
 * n isn't larger than that. */
void hkdf_expand(int which, const unsigned char *secret,
                 const void *info, size_t info_size,
                 unsigned char *out, size_t n);

/* HKDF-Expand-Label of TLS 1.3. The label is without its "tls13 ", such as
 * "c hs traffic". The context is nothing or a hash. */
#define LABEL_MAX   18
#define CONTEXT_MAX HASH_MAX
void hkdf_expand_label(int which, const unsigned char *secret,
                       const char *label,
                       const void *context, size_t context_size,
                       unsigned char *out, size_t n);

/* The PRF of TLS 1.2, for n bytes, not in the place of the secret. The seed is
 * both of the random numbers, or the hash of the handshake. */
void prf_12(int which, const void *secret, size_t secret_size,
            const char *label, const void *seed, size_t seed_size,
            unsigned char *out, size_t n);

/* Are they the same? Always looks at all of them. */
int same_bytes(const void *a, const void *b, size_t n);

/* Zeros, even if the compiler knows that nobody will look there again. */
void wipe(void *p, size_t n);

#endif
