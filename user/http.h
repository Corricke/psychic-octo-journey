#ifndef USER_HTTP_H
#define USER_HTTP_H

#include "inet.h"
#include "tls/tls.h"

/*
 * Get something from a web server without ever waiting for it: for programs
 * that have other things to do meanwhile, or several requests at once. With an
 * address that begins with https://, all that goes over the wire is encrypted,
 * and nothing is said or believed before the server has proved who it is.
 *
 *     char url[URL_MAX], buf[4096];
 *     const char *wrong = url_join(url, 0, "example.com");
 *     struct http *h = http_open(url);
 *     int n;
 *     while ((n = http_read(h, buf, sizeof(buf))) != 0 && n != -1) {
 *         if (n == HTTP_LATER)
 *             net_wait(http_wants(h), SECOND);     // or something else
 *         else
 *             write(1, buf, n);
 *     }
 *     if (n < 0)
 *         printf("%s\n", http_error(h));           // "example.com: no answer"
 *     http_close(h);
 *
 * The network starts by itself with the first request. No call takes longer
 * than about a millisecond. (Except for the very first one since OctoOS was
 * started, as some network cards need 50 for that, and for a few with https
 * that read /bin/roots.pem, which takes up to 10.)
 */

/* ---- addresses ---------------------------------------------------------- */

#define URL_MAX  2048           /* with the NUL */
#define HOST_MAX 256

/*
 * A link in the page `base`, or if that is null what somebody has typed, as a
 * whole address: "https://host/path", or "http://host:8080/path?question". Host
 * names are in lower case then, there is always a path, "." and ".." are gone
 * from it, and what can't be in an address, such as a space, is written as
 * %20. So two addresses for the same thing are mostly the same text. If nobody
 * has said which, it is http. `base` has to be such an address itself; `to`
 * must not be the memory of one of the others.
 *
 * What follows a # is left out, also in `base`: it is only a place in the page.
 * So a link that has nothing else gives `base`.
 *
 * Returns null, or why there is no such address: "bad host name in the address"
 * and the like. It says the same of every address that is for something else,
 * such as mailto:me@example.com. Then `to` is empty.
 */
const char *url_join(char to[URL_MAX], const char *base, const char *link);

/* What is in front of the colon in "mailto:me", which only an address of its
 * own has: how long that is, or 0. */
int url_scheme(const char *s);
/* Take "." and ".." out of a path that begins with a slash, up to a ? or #. */
void url_tidy(char *path);

/* ---- requests ----------------------------------------------------------- */

struct http;

/* Ask for an address, which can also be one that somebody has typed. Null if
 * there is no memory for it; what else is wrong is heard from http_read. */
struct http *http_open(const char *url);

/* What kinds of data are wanted, such as "image/png, image/gif": that is only
 * for the server to know. Right after http_open; the text isn't copied. */
void http_accept(struct http *h, const char *types);

/* Ask for it with https even if the address says http, and so for all that the
 * server sends us to. Right after http_open. */
void http_encrypt(struct http *h);

/*
 * The next bytes of the data, at most n of them, which is 1 or more. 0 at the
 * end of them, -1 if it has failed, also in the middle (see http_error), and
 * HTTP_LATER if there is nothing yet: call it again when http_wants says so,
 * but at least about once in a second, as it also looks at the time. All of the
 * work is done in here: finding the host, connecting, the greeting of https,
 * following the server to up to five other addresses, taking the head of the
 * answer apart.
 *
 * It gives up when the server has said nothing for 30 seconds, or when it has
 * sent no whole head a minute after the question. How long the data takes, and
 * how much there is of it, is only the caller's business. He may also take his
 * time: then the server has to wait, and if nobody has called this for some
 * seconds, its time begins anew.
 */
#define HTTP_LATER (-2)
int http_read(struct http *h, void *buf, int n);

/* Why it has failed, as a text of one line without control characters, such as
 * "example.com: connection refused". It is there until http_close. */
const char *http_error(const struct http *h);

/* Did the encryption fail? TLS_UNPROVEN: it isn't certain who the server is.
 * TLS_FOREIGN: it has no encryption that we have. TLS_NO_MEMORY: it needs some
 * 50 KB. TLS_CUT: perhaps all of the data has come, but the server has neither
 * told how much there is nor that this is the end. All others are nothing
 * special. */
enum tls_trouble http_trouble(const struct http *h);

/* After HTTP_LATER: what to wait for with net_wait, together with other things
 * perhaps. 0 if only time helps, as while the network comes up: try it again
 * a few ticks later. HTTP_BUSY: there is something to compute, so call it again
 * as soon as everybody else has had his turn (net_wait doesn't wait then). A
 * program that can't use net_wait, because it sleeps until something else
 * happens, can otherwise just look at every tick or two: an http_read that
 * finds nothing takes a few microseconds. */
#define HTTP_BUSY TLS_BUSY
unsigned http_wants(const struct http *h);

/* The address that it is at now: another one than at the beginning if a server
 * has sent us there. */
const char *http_url(const struct http *h);

/* The end of it, at any moment. h can be null. */
void http_close(struct http *h);

/* What the head of the answer says. Nothing in here has control characters or
 * other things than ASCII. */
struct http_info {
    int status;                 /* 200, or 404: that isn't an error here, and
                                 * the data is what the server says about it */
    char reason[80];            /* "404 Not Found": in the server's words */
    char url[URL_MAX];          /* where it was in the end: if that begins
                                 * with https, it has come encrypted */
    char host[HOST_MAX];        /* from there, without the port */
    char type[80];              /* "text/html; charset=utf-8", "" if unknown */
    unsigned length;            /* bytes of data to come, 0 if unknown */
    int packed;                 /* the data is compressed, though we say in
                                 * every request that we can't read that */
};
/* Null as long as there is none. After that it stays until http_close, whether
 * the data comes or not. */
const struct http_info *http_info(const struct http *h);

#endif
