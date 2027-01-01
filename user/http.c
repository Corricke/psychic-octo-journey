#include "lib.h"
#include "http.h"

/* Each request is always in one of a few states, and http_read does what can be
 * done in this one without waiting. What a server sends is never trusted: here
 * is all that looks at it. */

#define PATIENCE  (30 * SECOND) /* without a single byte */
#define HEAD_TIME (60 * SECOND) /* from the request to the data, and before
                                 * that, for the greeting of the encryption */
#define AWAY      (3 * SECOND)  /* the caller has done something else */
#define HEAD_MAX  65536         /* bytes of that, from one server */
#define REDIRECTS 5

/* ---- addresses ---------------------------------------------------------- */

static const char not_http[] = "only addresses with http:// or https:// work";
static const char too_long[] = "the address is too long";

/* How long "http://" or "https://" is, or 0 if there is neither. */
static int start_of(const char *url)
{
    return starts(url, "https://") ? 8 : starts(url, "http://") ? 7 : 0;
}

int url_scheme(const char *s)
{
    int n = 0;
    while ((lower(s[n]) >= 'a' && lower(s[n]) <= 'z') ||
           (n && s[n] && strchr("0123456789+-", s[n])))
        n++;
    return s[n] == ':' ? n : 0;
}

/* Put what is from s to end into to[], from n on. Returns why that can't be. */
static const char *set_path(char *to, int n, const char *s, const char *end)
{
    for (; s < end; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\t' || c == '\n' || c == '\r')
            continue;           /* a long one goes over several lines */
        int plain = c > ' ' && c < 0x7F && !strchr("\"<>", c);
        if (n + (plain ? 1 : 3) >= URL_MAX)
            return too_long;
        if (plain) {
            to[n++] = (char)c;
        } else {
            to[n++] = '%';
            to[n++] = "0123456789ABCDEF"[c >> 4];
            to[n++] = "0123456789ABCDEF"[c & 15];
        }
    }
    to[n] = '\0';
    return 0;
}

void url_tidy(char *path)
{
    char *to = path;
    const char *s = path, *end;
    for (; *s == '/'; s = end) {
        for (end = s + 1; *end && !strchr("/?#", *end); end++)
            ;
        int len = (int)(end - s);       /* with the slash */
        int up = len == 3 && s[1] == '.' && s[2] == '.';
        if (up)
            while (to > path && *--to != '/')
                ;
        if (!up && !(len == 2 && s[1] == '.')) {
            memmove(to, s, (size_t)len);
            to += len;
        } else if (*end != '/') {
            *to++ = '/';        /* what is left is a directory */
        }
    }
    memmove(to, s, strlen(s) + 1);
}

/* s is what follows the // in an address. */
static const char *set_host(char *to, const char *s, const char *end,
                            int https)
{
    int n = https ? 8 : 7, start = n;
    memcpy(to, https ? "https://" : "http://", 8);
    for (; s < end && !strchr("/?:", *s); s++) {
        char c = lower(*s);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '.' || c == '_') || n - start == HOST_MAX - 1)
            return "bad host name in the address";
        to[n++] = c;
    }
    if (n == start)
        return "no host name in the address";
    if (s < end && *s == ':') {
        unsigned port = 0;
        char digits[8];
        for (s++; s < end && *s >= '0' && *s <= '9' && port < 65536; s++)
            port = port * 10 + (unsigned)(*s - '0');
        if (!port || port > 65535 || (s < end && !strchr("/?", *s)))
            return "bad port in the address";
        if (port != (https ? 443 : 80)) {
            to[n++] = ':';
            for (const char *d = uint_text(digits + sizeof(digits), port, 10);
                 *d; d++)
                to[n++] = *d;
        }
    }
    to[n] = '/';
    const char *wrong = set_path(to, n + (s == end || *s != '/'), s, end);
    if (!wrong)
        url_tidy(to + n);
    return wrong;
}

/* A link that leaves out what stays the same. What follows a # in base doesn't
 * count. */
static const char *set_link(char *to, const char *base, const char *s,
                            const char *end)
{
    size_t host = (size_t)start_of(base), n;    /* how much of base stays */
    while (base[host] && base[host] != '/' && base[host] != '#')
        host++;
    if (s == end) {
        for (n = host; base[n] && base[n] != '#'; n++)
            ;
    } else if (*s == '/') {
        n = host;
    } else {
        size_t dir = host;
        for (n = host; base[n] && base[n] != '?' && base[n] != '#'; n++)
            if (base[n] == '/')
                dir = n + 1;
        if (*s != '?')
            n = dir;
    }
    int slash = n == host && (s == end || *s != '/');   /* base has none */
    if (n + (size_t)slash >= URL_MAX)
        return too_long;
    memcpy(to, base, n);
    if (slash)
        to[n++] = '/';
    const char *wrong = set_path(to, (int)n, s, end);
    if (!wrong)
        url_tidy(to + host);
    return wrong;
}

const char *url_join(char to[URL_MAX], const char *base, const char *link)
{
    const char *s = link, *end, *rest, *wrong;
    while (*s > '\0' && *s <= ' ')
        s++;
    for (end = s; *end && *end != '#'; end++)
        ;
    while (end > s && end[-1] > '\0' && end[-1] <= ' ')
        end--;

    *to = '\0';
    int https = (rest = starts(s, "https:")) != 0, n = url_scheme(s);
    if (https || (rest = starts(s, "http:")))
        s = rest;
    else if (n && (base || s[n + 1] < '0' || s[n + 1] > '9'))
        return not_http;        /* somebody may type localhost:80 */
    if (starts(s, "//"))
        wrong = set_host(to, s + 2, end,
                         https || (!rest && base && starts(base, "https:")));
    else if (rest)
        wrong = "no host name in the address";
    else if (base)
        wrong = start_of(base) ? set_link(to, base, s, end) : not_http;
    else
        wrong = set_host(to, s, end, 0);
    if (wrong)
        *to = '\0';
    return wrong;
}

/* ---- requests ----------------------------------------------------------- */

#define ALL 0xFFFFFFFFu         /* of the data: until they hang up */

static const char no_sense[] = "its answer makes no sense";

struct http {
    enum {
        NETWORK,                /* do we have an address? */
        NAME,                   /* and the server? */
        CALLING,                /* it doesn't answer the phone yet */
        ASKING,                 /* the request isn't all sent: with https, they
                                 * have to prove first who they are */
        HEAD,                   /* line by line */
        SIZE,                   /* of the next piece, in a line of its own */
        DATA,
        PIECE_END,              /* the end of a line, and nothing else */
        DONE,
        FAILED,
    } state;
    struct net_lookup name;
    unsigned port;
    int sock;                   /* or -1 */
    struct tls *tls;            /* what goes through that, or null */
    enum tls_trouble trouble;
    unsigned began;             /* when: all of it, */
    unsigned asked, heard;      /* the request, and the last byte, */
    unsigned read;              /* and the last call of http_read */
    int hops;                   /* how often we have been sent elsewhere */

    int pos, end;               /* what is still to be read of in[], and
                                 * before that, to be sent */
    int len;                    /* of line[] */
    unsigned head;              /* bytes of all lines */
    int pieces;                 /* the data comes in pieces */
    unsigned left;              /* bytes of it, or of this piece */
    int moved;                  /* the head sends us to next[], */
    int cut;                    /* which isn't all of that address */
    int has_info;               /* it won't change any more */
    const char *accept;         /* see http_accept */
    int encrypt;                /* and http_encrypt */
    const char *error;          /* one that is always there, or text[] */
    struct http_info info;

    /* This is only looked at when something has been put there. */
    char text[HOST_MAX + 256];
    char in[4096];              /* what has come */
    char line[URL_MAX];         /* the start of a line of the head */
    char next[URL_MAX];
};

/* What a server says is shown, but never with control characters. */
static void copy_clean(char *to, size_t size, const char *s)
{
    size_t n = 0;
    for (; *s && n < size - 1; s++)
        to[n++] = *s < ' ' || *s > '~' ? '?' : *s;
    to[n] = '\0';
}

/* The value in a line of the head: what follows the name and the colon. */
static const char *value(const char *line, const char *name)
{
    const char *s = starts(line, name);
    while (s && (*s == ' ' || *s == '\t'))
        s++;
    return s;
}

static int is_encrypted(const struct http *h)
{
    return start_of(h->info.url) == 8;
}

static void hang_up(struct http *h)
{
    if (h->state == NAME)
        net_lookup_end(&h->name);
    tls_close(h->tls);
    h->tls = 0;
    if (h->sock >= 0)
        discard(h->sock);       /* at once, whatever they still send */
    h->sock = -1;
}

static void fail(struct http *h, const char *why)
{
    hang_up(h);
    h->state = FAILED;
    h->error = why;
}

static void host_fails(struct http *h, const char *why)
{
    snprintf(h->text, sizeof(h->text), "%s: %s", h->info.host, why);
    fail(h, h->text);
}

/* The same for what the encryption has to say. */
static void tls_fails(struct http *h)
{
    h->trouble = tls_trouble(h->tls);
    host_fails(h, tls_error(h->tls));
}

/* Begin with the address in info.url. */
static void start(struct http *h)
{
    size_t size = strlen(h->info.url) + 1;
    if (h->encrypt && !is_encrypted(h)) {
        if (size == URL_MAX) {
            fail(h, too_long);
            return;
        }
        memmove(h->info.url + 5, h->info.url + 4, size - 4);
        h->info.url[4] = 's';
    }
    const char *s = h->info.url + start_of(h->info.url);
    int n = 0;
    for (; *s != ':' && *s != '/'; s++)
        h->info.host[n++] = *s;
    h->info.host[n] = '\0';
    h->port = is_encrypted(h) ? 443 : 80;
    if (*s == ':')
        for (h->port = 0, s++; *s != '/'; s++)
            h->port = h->port * 10 + (unsigned)(*s - '0');
    h->pos = h->end = h->len = 0;
    h->head = 0;
    h->info.status = 0;
    h->state = NETWORK;
}

struct http *http_open(const char *url)
{
    struct http *h = malloc(sizeof(*h));
    if (!h)
        return 0;
    memset(h, 0, offsetof(struct http, text));
    h->sock = -1;
    h->began = ticks();
    h->error = "";
    h->accept = "*/*";
    const char *wrong = url_join(h->info.url, 0, url);
    if (wrong)
        fail(h, wrong);
    else
        start(h);
    return h;
}

void http_accept(struct http *h, const char *types)
{
    h->accept = types;
}

void http_encrypt(struct http *h)
{
    h->encrypt = 1;
    if (h->state != FAILED)
        start(h);
}

/* Somebody has answered the phone. */
static void begin_to_ask(struct http *h)
{
    char port[8] = "";
    if (h->port != (is_encrypted(h) ? 443 : 80))
        snprintf(port, sizeof(port), ":%u", h->port);
    snprintf(h->in, sizeof(h->in),
             "GET %s HTTP/1.1\r\nHost: %s%s\r\n"
             "User-Agent: OctoOS\r\nAccept: %s\r\n"
             "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
             strchr(h->info.url + start_of(h->info.url), '/'), h->info.host,
             port, h->accept);
    h->end = (int)strlen(h->in);
    h->asked = h->heard = ticks();
    h->state = ASKING;
    if (is_encrypted(h) && !(h->tls = tls_open(h->sock, h->info.host))) {
        h->trouble = TLS_NO_MEMORY;
        fail(h, "there isn't enough memory for the encryption");
    }
}

/* Has it gone on for too long? Then that is the end, and 1. Also if there is
 * always something to do: a server can see to that. */
static int is_late(struct http *h)
{
    if (h->tls && (int)(tls_heard(h->tls) - h->heard) > 0)
        h->heard = tls_heard(h->tls);
    int silent = ticks() - h->heard > PATIENCE;
    int late = h->state <= HEAD && ticks() - h->asked > HEAD_TIME;
    if (silent || late)
        host_fails(h, silent ? "it has stopped answering"
                             : "it takes too long to answer");
    return silent || late;
}

/* Send the request, or what is left of it. 0 if that has to wait. */
static int ask(struct http *h)
{
    int size = h->end - h->pos;
    int n = h->tls ? tls_write(h->tls, h->in + h->pos, size)
                   : write(h->sock, h->in + h->pos, size);
    if (h->tls && n == TLS_LATER)
        return is_late(h);
    if (n < 0 && h->tls) {
        tls_fails(h);
    } else if (n < 0) {
        host_fails(h, net_error(n));
    } else if ((h->pos += n) == h->end) {
        h->pos = h->end = 0;
        h->asked = h->heard = ticks();
        h->state = HEAD;
    }
    return 1;
}

/* A step on the way to the server. 0 if there is nothing to do now. None of
 * these can last for more than a few seconds: the kernel and net_lookup see to
 * that. */
static int reach(struct http *h)
{
    unsigned ip;
    int rc;
    if (h->state == NETWORK) {
        rc = net_ready(h->began);
        if (rc == 0) {
            net_lookup_begin(&h->name, h->info.host);
            h->state = NAME;
        }
    } else if (h->state == NAME) {
        rc = net_lookup_step(&h->name, &ip);
        if (rc == 0) {
            rc = net_begin(ip, h->port);
            /* If our address has gone just now, that begins again. */
            h->state = rc == NET_NOT_YET ? NETWORK : CALLING;
            if (rc >= 0)
                h->sock = rc;
        }
    } else {
        rc = net_wait(CAN_WRITE(h->sock), 0);
        if (rc > 0)
            begin_to_ask(h);
        else if (!rc)
            rc = NET_NOT_YET;
    }

    if (rc == NET_NOT_YET)
        return 0;
    if (rc < 0 && h->state == NETWORK)
        fail(h, net_error(rc)); /* that isn't the server's fault */
    else if (rc < 0)
        host_fails(h, net_error(rc));
    return 1;
}

/* As read, but HTTP_LATER if there is nothing yet. */
static int hear(struct http *h)
{
    if (h->tls)
        return tls_read(h->tls, h->in, sizeof(h->in));
    int n = net_wait(CAN_READ(h->sock), 0);
    return n > 0 ? read(h->sock, h->in, sizeof(h->in)) : n ? n : HTTP_LATER;
}

/* Get more into the empty buffer. 0 if there is nothing to be had now. */
static int fill(struct http *h)
{
    int n = hear(h);
    if (n == HTTP_LATER)
        return is_late(h);
    /* Encryption tells a proper end from a connection that somebody has cut.
     * That matters if nothing else says how much there should be. */
    int cut = h->tls && n < 0 && tls_trouble(h->tls) == TLS_CUT;
    h->pos = h->end = 0;
    if (n > 0) {
        h->end = n;
        h->heard = ticks();
    } else if (n < 0 && h->tls && !cut) {
        tls_fails(h);
    } else if (n < 0 && !cut) {
        host_fails(h, net_error(n));
    } else if (h->state == HEAD) {
        host_fails(h, h->info.status
                      ? "it hung up in the middle of its answer"
                      : "it hung up without an answer");
    } else if (h->state != DATA || h->left != ALL) {
        host_fails(h, "the connection ended too early");
    } else if (cut) {
        h->trouble = TLS_CUT;
        host_fails(h, "it hung up without saying whether this is all");
    } else {
        h->state = DONE;
    }
    return 1;
}

/* "HTTP/1.1 404 Not Found" */
static void status_line(struct http *h)
{
    const char *s = starts(h->line, "http/1.");
    int status = 0;
    if (s && s[0] >= '0' && s[0] <= '9' && s[1] == ' ')
        for (s += 2; *s >= '0' && *s <= '9' && status < 1000; s++)
            status = status * 10 + (*s - '0');
    if (status < 100 || status > 999) {
        host_fails(h, "that is not a web server");
        return;
    }
    struct http_info *i = &h->info;
    i->status = status;
    copy_clean(i->reason, sizeof(i->reason), h->line + 9);
    i->type[0] = '\0';
    i->length = 0;
    i->packed = 0;
    h->left = ALL;
    h->pieces = h->moved = 0;
}

/* The number after Content-Length: and nothing else. More than 4 GB count as
 * that many. */
static void set_length(struct http *h, const char *s)
{
    unsigned n = 0;
    const char *first = s;
    for (; *s >= '0' && *s <= '9'; s++)
        n = n < 400000000 ? n * 10 + (unsigned)(*s - '0') : ALL - 1;
    if (s == first || (*s && *s != ' ' && *s != '\t'))
        host_fails(h, no_sense);
    h->left = h->info.length = n;
}

static void head_line(struct http *h)
{
    const char *line = h->line, *s;
    if ((s = value(line, "location:"))) {
        h->moved = *s != '\0';
        h->cut = h->len == URL_MAX - 1;
        memcpy(h->next, s, strlen(s) + 1);
    } else if ((s = value(line, "content-type:"))) {
        copy_clean(h->info.type, sizeof(h->info.type), s);
    } else if ((s = value(line, "content-encoding:"))) {
        h->info.packed = *s && !starts(s, "identity");
    } else if ((s = value(line, "transfer-encoding:"))) {
        for (; *s; s++)
            if (starts(s, "chunked"))
                h->pieces = 1;
    } else if ((s = value(line, "content-length:")) && !h->pieces) {
        set_length(h, s);
    }
}

/* Go on where the server sends us. The line of the head has been read, so that
 * there is room for the address. */
static void go_on(struct http *h)
{
    const char *wrong = h->cut ? too_long
                               : url_join(h->line, h->info.url, h->next);
    if (h->hops++ == REDIRECTS) {
        host_fails(h, "it only sends us from one place to the next");
    } else if (wrong) {
        fail(h, wrong);
    } else {
        hang_up(h);
        memcpy(h->info.url, h->line, URL_MAX);
        start(h);
    }
}

static void head_end(struct http *h)
{
    int status = h->info.status;
    if (status < 200) {         /* only says that there is more to come */
        h->info.status = 0;
        return;
    }
    if (h->moved && ((status >= 300 && status <= 303) || status == 307 ||
                     status == 308)) {
        go_on(h);
        return;
    }
    h->has_info = 1;
    if (status == 204 || status == 304)
        h->left = h->pieces = 0;        /* these never have any data */
    if (h->pieces || !h->left)
        h->info.length = 0;
    h->state = h->pieces ? SIZE : DATA;
}

/* How long the next piece is, in hexadecimal. */
static void size_line(struct http *h)
{
    const char *s = h->line;
    unsigned n = 0;
    /* If it is too much, what follows is wrong. */
    for (; hex_digit(*s) >= 0 && !(n >> 24); s++)
        n = n << 4 | (unsigned)hex_digit(*s);
    if (s == h->line || (*s && *s != ';' && *s != ' '))
        host_fails(h, no_sense);
    else if (n)
        h->state = DATA;
    else
        h->state = DONE;        /* whatever they still say after that */
    h->left = n;
    h->head = 0;
}

/* Take the next line, or what there is of it. What doesn't fit is left out. */
static void take_line(struct http *h)
{
    while (h->pos < h->end) {
        char c = h->in[h->pos++];
        if (++h->head > HEAD_MAX) {
            host_fails(h, no_sense);
            return;
        }
        if (c != '\n') {
            if (h->len < URL_MAX - 1)
                h->line[h->len++] = c;
            continue;
        }
        if (h->len && h->line[h->len - 1] == '\r')
            h->len--;
        h->line[h->len] = '\0';
        if (h->state == SIZE)
            size_line(h);
        else if (h->state == PIECE_END && h->len)
            host_fails(h, no_sense);
        else if (h->state == PIECE_END)
            h->state = SIZE;
        else if (!h->info.status)
            status_line(h);
        else if (h->len)
            head_line(h);
        else
            head_end(h);
        h->len = 0;
        return;
    }
}

int http_read(struct http *h, void *buf, int n)
{
    unsigned now = ticks();
    int got = 0, looked = 0;
    /* If nobody has waited for the server meanwhile, its time begins anew. */
    if (now - h->read > AWAY)
        h->asked = h->heard = now;
    h->read = now;
    for (;;) {
        if (h->state == DONE || h->state == FAILED) {
            if (got)
                return got;
            /* Only now, when the caller has done his work with all of it: for
             * the server, that is the end. */
            tls_close(h->tls);
            h->tls = 0;
            if (h->sock >= 0)
                close(h->sock);
            h->sock = -1;
            return h->state == DONE ? 0 : -1;
        }
        if (h->state < HEAD) {
            if (!(h->state == ASKING ? ask(h) : reach(h)))
                return HTTP_LATER;
        } else if (h->state == DATA && !h->left) {
            if (h->pieces)
                h->state = PIECE_END;
            else
                h->state = DONE;
        } else if (h->pos == h->end) {
            /* Only one look for each call, so that it doesn't take long. */
            if (got || looked++ || !fill(h))
                return got ? got : HTTP_LATER;
        } else if (h->state != DATA) {
            take_line(h);
        } else if (got == n) {
            return got;
        } else {
            unsigned part = (unsigned)(h->end - h->pos);
            if (part > (unsigned)(n - got))
                part = (unsigned)(n - got);
            if (part > h->left)
                part = h->left;
            memcpy((char *)buf + got, h->in + h->pos, part);
            h->pos += (int)part;
            got += (int)part;
            if (h->left != ALL)
                h->left -= part;
        }
    }
}

const char *http_error(const struct http *h)
{
    return h->error;
}

enum tls_trouble http_trouble(const struct http *h)
{
    return h->trouble;
}

const char *http_url(const struct http *h)
{
    return h->info.url;
}

unsigned http_wants(const struct http *h)
{
    if (h->tls)
        return tls_wants(h->tls);
    switch (h->state) {
    case NETWORK:
    case DONE:
    case FAILED:
        return 0;
    case NAME:
        return net_lookup_wants(&h->name);
    case CALLING:
        return CAN_WRITE(h->sock);
    default:
        return CAN_READ(h->sock);
    }
}

void http_close(struct http *h)
{
    if (h)
        hang_up(h);
    free(h);
}

const struct http_info *http_info(const struct http *h)
{
    return h->has_info ? &h->info : 0;
}
