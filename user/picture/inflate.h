#ifndef PICTURE_INFLATE_H
#define PICTURE_INFLATE_H

/*
 * Unpacks what zlib has packed (RFC 1950 and 1951), in small pieces. The bytes
 * that have come out are still needed after that: later ones are copies of
 * them, from up to 32 KB before.
 */

#define WINDOW     32768
#define FAST_BITS  9

/* A code: the symbols in the order of their bits, and how many of them have so
 * many bits. Short ones are found with one look. */
struct code {
    unsigned short fast[1 << FAST_BITS];        /* symbol * 16 + bits, or 0 */
    unsigned short count[16];
    unsigned short symbol[288];
};

struct inflate {
    /* From the caller. When what is there has been used up, it is asked for
     * more, and answers 0 if there is none. */
    const unsigned char *at, *end;
    int (*more)(struct inflate *z);
    void *data;

    enum {
        Z_BEGIN, Z_BLOCK, Z_STORED, Z_CODES,
        Z_ENDED, Z_WRONG, Z_CUT_OFF             /* nothing more comes */
    } state;
    int last;                   /* the block that is being read */
    int work;                   /* so much of it was done besides the bytes: 1
                                 * is about as long as one of them takes */
    unsigned hold;              /* bits that have been taken from the bytes */
    int bits;
    int missing;                /* bits of it that aren't in the file */
    int stored;                 /* so many bytes of a block follow as they
                                 * are */
    int length;                 /* so many are still to be copied, */
    unsigned distance;          /* from so far back */
    struct code literals, distances;
    int usual;                  /* these are the usual ones */
    unsigned out;               /* bytes that have come out, more or less: it
                                 * stays above WINDOW once it is there */
    unsigned char window[WINDOW];
};

/* The next bytes, at most so many, and n of them. n can be 0 before the end:
 * then the state says whether there is more to come. */
const unsigned char *inflate(struct inflate *z, int most, int *n);

#endif
