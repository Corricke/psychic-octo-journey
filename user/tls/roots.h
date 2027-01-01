#ifndef TLS_ROOTS_H
#define TLS_ROOTS_H

#include "certificate.h"

/*
 * Those whose signatures OctoOS believes: /bin/roots.pem. A program reads all
 * of it when it needs one for the first time, and remembers whose certificate
 * is where. Later it only reads the one that it needs.
 */
#define ROOTS_FILE "/bin/roots.pem"

/*
 * Look for the root with this name, in steps of less than a millisecond.
 * `*from` is 0 for the first one of that name, and then what this has put there
 * for the next.
 *
 * CRYPTO_BUSY: call it again. 1: c is the certificate, and *bytes its memory,
 * to be freed. 0: there is none, or no more. -1: the file can't be read, or
 * ROOTS_NO_MEMORY (see roots_error for both).
 *
 * Only one can look at a time, `who`; others are told CRYPTO_BUSY until he has
 * his answer, or gives up with roots_leave, or hasn't called this for a second.
 */
#define ROOTS_NO_MEMORY (-2)
int roots_find(const void *who, const struct bytes *name, int *from,
               struct certificate *c, unsigned char **bytes);
void roots_leave(const void *who);
const char *roots_error(void);

#endif
