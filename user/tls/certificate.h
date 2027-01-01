#ifndef TLS_CERTIFICATE_H
#define TLS_CERTIFICATE_H

#include <stddef.h>
#include "curve.h"

/*
 * Certificates (X.509, RFC 5280): what is in one, and whether a server's leads
 * to somebody whom OctoOS knows. Everything in here comes from a stranger, so
 * what isn't exactly as it should be is refused.
 */

/* Some of somebody's bytes. */
struct bytes {
    const unsigned char *at;
    size_t size;
};
int bytes_equal(const struct bytes *a, const struct bytes *b);

struct date {
    int year, month, day;
    long long seconds;          /* since 1970 began */
};
/* Only if there is such a day and such a time: otherwise 0. */
int date_set(struct date *d, int year, int month, int day,
             int hour, int minute, int second);

enum key_kind { KEY_OTHER, KEY_RSA, KEY_P256, KEY_P384 };

/* The digest of what is signed, and for RSA the padding. */
struct scheme {
    int hash;                   /* HASH_256 and so on; 0: none that we know */
    int padding;                /* as in curve.h, or 0 for ECDSA */
};

/* All of its bytes are those that it was read from, so they have to stay. */
struct certificate {
    struct bytes signed_part;
    struct scheme scheme;       /* how somebody has signed that, */
    struct bytes signature;
    struct bytes issuer;        /* and who; as they are in the certificate */
    struct bytes subject;
    struct date from, until;
    enum key_kind key;
    struct bytes public;        /* the point, or the modulus of RSA */
    unsigned exponent;
    struct bytes names;         /* what is in subjectAltName */
    struct bytes allowed, denied;       /* name constraints: null if none */
    int is_ca;
    int path;                   /* so many others below it, or -1: any */
    int usage;                  /* the first byte of keyUsage, or -1 */
    int for_servers;            /* extKeyUsage says so, or there is none, */
    int for_all;                /* or it only says "any" */
    int unknown;                /* it says that whoever doesn't understand all
                                 * of it can't use it, and we don't */
};

/* 1, or 0 if these bytes aren't a certificate. */
int certificate_read(struct certificate *c, const void *bytes, size_t n);

/* Does it name this host: a name in small letters, or an address? */
int certificate_names(const struct certificate *c, const char *host);

/* Begin to check what the owner of the certificate has signed. 0 if that isn't
 * possible with his key. */
int certificate_check(struct check *k, const struct certificate *c,
                      const struct scheme *s, const unsigned char *digest,
                      const struct bytes *signature);

/* ---- the way to somebody whom we know ----------------------------------- */

#define CHAIN_MOST  16          /* certificates of a server that count */
#define CHAIN_DEEP  8           /* on the way from the first to a root */
#define CHAIN_TRIES 24          /* signatures that are checked */

/* A CA can be one for some names only. */
struct comparison {
    int whose;                  /* on the way */
    struct bytes left;          /* names of his that are still to come */
    struct bytes name;          /* the one that it is at, */
    int kind;                   /* and of which kind that is */
    int denied;                 /* it is compared with those that are denied, */
    struct bytes limits;        /* and these are still to come. */
    int any, inside;            /* There was one of its kind, that it is in */
};

struct chain {
    enum {
        READ, NEXT_ROOT, NEXT_SENT, NAMES, DIGEST, SIGNATURE, GOOD, BAD
    } state;
    const char *host;
    struct date now;
    long long earliest, latest; /* what the clock could mean */
    struct bytes given[CHAIN_MOST];
    struct certificate sent[CHAIN_MOST];        /* the first is its own */
    int count, read;
    struct certificate root;    /* the one we are trying */
    unsigned char *root_bytes;
    struct {
        const struct certificate *c;
        int next;               /* who comes after the one that we try */
    } way[CHAIN_DEEP];
    int deep;                   /* the last on the way, */
    const struct certificate *by;       /* and who may have signed it */
    struct comparison names;
    size_t letters;             /* that have been compared */
    int tries;
    struct hash hash;
    size_t hashed;
    struct check check;
    int no_memory;              /* that was the reason why not */
    int alert;                  /* why not, as a number of TLS, */
    int how_deep;               /* found there, */
    char why[200];              /* and in words */
};

/*
 * The certificates that a server has sent, its own first, for this host: a
 * name in small letters, or an address. The bytes and the name have to stay.
 * `now` is what the clock says. It has the time of the place where the computer
 * is, and nobody has told us which place that is; so a certificate counts as
 * valid if it is that somewhere on Earth.
 */
void chain_begin(struct chain *c, const char *host, const struct date *now);
void chain_add(struct chain *c, const void *bytes, size_t n);

/* CRYPTO_BUSY, 1: the server's certificate is c->sent[0], and that belongs to
 * the host; or 0, then c->why says why not. */
int chain_step(struct chain *c);
void chain_end(struct chain *c);

#endif
