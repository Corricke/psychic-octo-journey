#ifndef TLS_CIPHER_H
#define TLS_CIPHER_H

#include <stddef.h>
#include <stdint.h>

/*
 * The three ciphers of TLS 1.3 that also say whether what they get is what has
 * been sent: AES-GCM (FIPS 197, SP 800-38D) with keys of 128 and 256 bits, and
 * ChaCha20-Poly1305 (RFC 8439). How long they take depends on the sizes only.
 */

/* Which one: these are the numbers of the suites in TLS 1.3. (Those of TLS
 * 1.2 are others, for the same three ciphers.) */
#define CIPHER_AES_128_GCM       0x1301
#define CIPHER_AES_256_GCM       0x1302
#define CIPHER_CHACHA20_POLY1305 0x1303

#define CIPHER_NONCE   12       /* bytes */
#define CIPHER_TAG     16
#define CIPHER_KEY_MAX 32
#define CIPHER_PIECE   64

struct cipher {                 /* one for each direction */
    int which;
    int rounds;                 /* AES */
    uint32_t key[15 * 8];       /* AES: in the form that aes_blocks wants */
    uint32_t hash_key[5];       /* H of GCM, or r of Poly1305 */
    uint32_t sum[5];            /* of all until now, */
    uint32_t last[4];           /* and what is added to it at the end */
    uint32_t counter[4];        /* the nonce and the number of the block */
    uint32_t extra_size, size;  /* bytes */
};

/* The key has cipher_key_size(which) bytes. */
void cipher_begin(struct cipher *c, int which, const unsigned char *key);
int cipher_key_size(int which);

/* Encrypt n bytes where they are, and write the tag. `extra` is sent as it is,
 * but the tag speaks for it, too. A key and a nonce may be used together only
 * once, ever. */
void seal(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
          const void *extra, size_t extra_size,
          unsigned char *bytes, size_t n, unsigned char tag[CIPHER_TAG]);

/* The other way. If it returns 0, the tag is wrong: somebody has changed
 * something, and all of the bytes are zeros now. (Not "open", which is the name
 * of a system call.) */
int unseal(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
           const void *extra, size_t extra_size,
           unsigned char *bytes, size_t n, const unsigned char tag[CIPHER_TAG]);

/* The same in pieces, since a long record takes longer than somebody who has a
 * window to draw may be away: seal_begin, seal_add as often as needed, and
 * seal_end. Each piece but the last must be a multiple of CIPHER_PIECE bytes.
 *
 * What unseal_add has decrypted may have been written by anybody until
 * unseal_end has returned 1: nobody may use any of it before. If it returns 0,
 * the caller wipes it. */
void seal_begin(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
                const void *extra, size_t extra_size);
void seal_add(struct cipher *c, unsigned char *bytes, size_t n);
void seal_end(struct cipher *c, unsigned char tag[CIPHER_TAG]);

void unseal_begin(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
                  const void *extra, size_t extra_size);
void unseal_add(struct cipher *c, unsigned char *bytes, size_t n);
int unseal_end(struct cipher *c, const unsigned char tag[CIPHER_TAG]);

#endif
