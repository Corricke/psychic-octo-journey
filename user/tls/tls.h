#ifndef TLS_TLS_H
#define TLS_TLS_H

/*
 * An encrypted connection to a server that has proved who it is: TLS 1.3 (RFC
 * 8446) or 1.2 (RFC 5246). It is used as http.h is, and never waits either:
 *
 *     struct tls *t = tls_open(sock, "example.com");
 *     while ((n = tls_write(t, question, size)) == TLS_LATER)
 *         net_wait(tls_wants(t), SECOND);
 *     while ((n = tls_read(t, buf, sizeof(buf))) != 0 && n != -1) {
 *         if (n == TLS_LATER)
 *             net_wait(tls_wants(t), SECOND);
 *         else
 *             ...
 *     }
 *     if (n < 0)
 *         printf("%s\n", tls_error(t));
 *     tls_close(t);
 *     close(sock);
 *
 * Both of them do all of the work, also that of the greeting before the first
 * byte goes anywhere: it takes some 40 KB of memory, and later 23. One call
 * takes about a millisecond. That is why tls_wants can say TLS_BUSY: there is
 * something to compute, so call the same function again without waiting.
 * (net_wait returns at once then, which is just as good.)
 *
 * Nobody watches the time in here. Whoever calls this gives up when he has
 * waited for long enough; tls_heard tells him when the last byte came.
 */
#define TLS_LATER (-2)
#define TLS_BUSY  0x80000000u

struct tls;

/* sock is a connection that is there already (see net_begin), and is still the
 * caller's: he closes it after tls_close. host is the name in the address that
 * the server has to prove, in small letters, or an address such as 10.0.2.2.
 * Null if there is no memory for it. */
struct tls *tls_open(int sock, const char *host);

/* The next bytes, at most n of them. 0 at the end if the server has said that
 * it is the end, -1 if something has gone wrong, or TLS_LATER. */
int tls_read(struct tls *t, void *buf, int n);
/* Returns how many of the n bytes have been taken, at least one of them; -1; or
 * TLS_LATER, as long as nobody knows who the server is. */
int tls_write(struct tls *t, const void *buf, int n);

/* After TLS_LATER: what to wait for with net_wait, or TLS_BUSY. */
unsigned tls_wants(const struct tls *t);
unsigned tls_heard(const struct tls *t);        /* in ticks() */

/* After -1: one plain line to put behind the server's name, such as "its
 * certificate is for example.org"; and what kind of trouble it is. */
const char *tls_error(const struct tls *t);
enum tls_trouble {
    TLS_FINE,
    TLS_BROKEN,                 /* the connection, or what came through it, or
                                 * something that OctoOS needs for it */
    TLS_CUT,                    /* it was broken off, though all that was read
                                 * is right. Who knows how much there should be
                                 * can see whether something is missing */
    TLS_UNPROVEN,               /* the server can't prove who it is: somebody
                                 * could be in between */
    TLS_FOREIGN,                /* it has no encryption that OctoOS has, or it
                                 * seems so: it hung up at once, or said
                                 * something else */
    TLS_NO_MEMORY,
};
enum tls_trouble tls_trouble(const struct tls *t);

/* At any moment. t can be null. */
void tls_close(struct tls *t);

#endif
