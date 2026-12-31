#include "lib.h"
#include "http.h"

/* Each request is always in one of a few states, and http_read does what can be
 * done in this one without waiting. What a server sends is never trusted: here
 * is all that looks at it. */

#define PATIENCE  (30 * SECOND) /* without a single byte */
#define HEAD_TIME (60 * SECOND) /* from the request to the data */
#define HEAD_MAX  65536         /* bytes of that, from one server */
#define REDIRECTS 5

/* ---- addresses ---------------------------------------------------------- */

static const char wants_https[] =
    "https: OctoOS can only do http, without encryption";
static const char sent_to_https[] =
    "the server wants https: OctoOS can only do http, without encryption";
static const char not_http[] = "only addresses with http:// work";
static const char too_long[] = "the address is too long";

int url_is_https(const char *why)
{
    return why == wants_https || why == sent_to_https;
}

/* If s begins with this, in any case, what follows it, else 0. */
static const char *after(const char *s, const char *start)
{
    while (*start)
        if (lower(*s++) != *start++)
            return 0;
    return s;
}

/* Is there a word and a colon, like mailto: ? But localhost:80 is a host. */
static int other_scheme(const char *s)
{
    int n = 0;
    while ((lower(s[n]) >= 'a' && lower(s[n]) <= 'z') || s[n] == '+')
        n++;
    return n && s[n] == ':' && !(s[n + 1] >= '0' && s[n + 1] <= '9');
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

/* Take "." and ".." out of a path, up to its question. */
static void remove_dots(char *path)
{
    char *to = path;
    const char *s = path, *end;
    for (; *s == '/'; s = end) {
        for (end = s + 1; *end && *end != '/' && *end != '?'; end++)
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
    int n = 7, start = n;
    memcpy(to, "http://", 7);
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
        if (port != 80 && !(https && port == 443)) {
            to[n++] = ':';
            for (const char *d = uint_text(digits + sizeof(digits), port, 10);
                 *d; d++)
                to[n++] = *d;
        }
    }
    to[n] = '/';
    const char *wrong = set_path(to, n + (s == end || *s != '/'), s, end);
    if (!wrong)
        remove_dots(to + n);
    return wrong;
}

/* A link that leaves out what stays the same. What follows a # in base doesn't
 * count. */
static const char *set_link(char *to, const char *base, const char *s,
                            const char *end)
{
    size_t host = 7, n;         /* how much of base stays */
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
        remove_dots(to + host);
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
    int https = (rest = after(s, "https:")) != 0;
    if (https || (rest = after(s, "http:")))
        s = rest;
    else if (other_scheme(s))
        return not_http;
    if (after(s, "//"))
        wrong = set_host(to, s + 2, end, https);
    else if (rest)
        wrong = "no host name in the address";
    else if (base)
        wrong = after(base, "http://") ? set_link(to, base, s, end) : not_http;
    else
        wrong = set_host(to, s, end, 0);
    if (wrong)
        *to = '\0';
    return https ? wants_https : wrong;
}

/* ---- requests ----------------------------------------------------------- */

#define ALL 0xFFFFFFFFu         /* of the data: until they hang up */

static const char no_sense[] = "its answer makes no sense";
static const char too_early[] = "the connection ended too early";

struct http {
    enum {
        NETWORK,                /* do we have an address? */
        NAME,                   /* and the server? */
        CALLING,                /* it doesn't answer the phone yet */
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
    unsigned began;             /* when: all of it, */
    unsigned asked, heard;      /* the request, and the last byte */
    int hops;                   /* how often we have been sent elsewhere */

    int pos, end;               /* what is still to be read of in[] */
    int len;                    /* of line[] */
    unsigned head;              /* bytes of all lines */
    int pieces;                 /* the data comes in pieces */
    unsigned left;              /* bytes of it, or of this piece */
    int moved;                  /* the head sends us to next[] */
    const char *wrong;          /* why we can't go there, or null */
    int has_info;               /* it won't change any more */
    const char *error;          /* one that is always there, or text[] */
    struct http_info info;

    /* This is only looked at when something has been put there. */
    char text[HOST_MAX + 128];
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
    const char *s = after(line, name);
    while (s && (*s == ' ' || *s == '\t'))
        s++;
    return s;
}

static void hang_up(struct http *h)
{
    if (h->state == NAME)
        net_lookup_end(&h->name);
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

/* Begin with the address in info.url. */
static void start(struct http *h)
{
    const char *s = h->info.url + 7;
    int n = 0;
    for (; *s != ':' && *s != '/'; s++)
        h->info.host[n++] = *s;
    h->info.host[n] = '\0';
    h->port = 80;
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
    const char *wrong = url_join(h->info.url, 0, url);
    if (wrong)
        fail(h, wrong);
    else
        start(h);
    return h;
}

/* Send the request. There is always room for it: it is the first thing. */
static int ask(struct http *h)
{
    char port[8] = "";
    if (h->port != 80)
        snprintf(port, sizeof(port), ":%u", h->port);
    snprintf(h->in, sizeof(h->in),
             "GET %s HTTP/1.1\r\nHost: %s%s\r\n"
             "User-Agent: OctoOS\r\nAccept: */*\r\n"
             "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
             strchr(h->info.url + 7, '/'), h->info.host, port);
    h->asked = h->heard = ticks();
    h->state = HEAD;
    return write(h->sock, h->in, (int)strlen(h->in));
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
        rc = rc > 0 ? ask(h) : rc ? rc : NET_NOT_YET;
    }

    if (rc == NET_NOT_YET)
        return 0;
    if (rc < 0 && h->state == NETWORK)
        fail(h, net_error(rc)); /* that isn't the server's fault */
    else if (rc < 0)
        host_fails(h, net_error(rc));
    return 1;
}

/* Get more into the empty buffer. 0 if there is nothing to be had now. */
static int fill(struct http *h)
{
    int silent = ticks() - h->heard > PATIENCE;
    int late = h->state == HEAD && ticks() - h->asked > HEAD_TIME;
    /* If this program itself had no time to look, there may be something that
     * the kernel only sees when somebody waits for it. */
    int n = net_wait(CAN_READ(h->sock), silent || late);
    if (!n && !silent && !late)
        return 0;
    if (!n) {
        host_fails(h, silent ? "it has stopped answering"
                             : "it takes too long to answer");
        return 1;
    }
    h->pos = h->end = 0;
    if (n > 0)
        n = read(h->sock, h->in, sizeof(h->in));
    if (n > 0) {
        h->end = n;
        h->heard = ticks();
    } else if (n < 0) {
        host_fails(h, net_error(n));
    } else if (h->state == HEAD) {
        host_fails(h, h->info.status
                      ? "it hung up in the middle of its answer"
                      : "it hung up without an answer");
    } else if (h->state == DATA && h->left == ALL) {
        h->state = DONE;
    } else {
        host_fails(h, too_early);
    }
    return 1;
}

/* "HTTP/1.1 404 Not Found" */
static void status_line(struct http *h)
{
    const char *s = after(h->line, "http/1.");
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
        h->wrong = h->len == URL_MAX - 1    /* it isn't all of it */
            ? too_long : url_join(h->next, h->info.url, s);
    } else if ((s = value(line, "content-type:"))) {
        copy_clean(h->info.type, sizeof(h->info.type), s);
    } else if ((s = value(line, "content-encoding:"))) {
        h->info.packed = *s && !after(s, "identity");
    } else if ((s = value(line, "transfer-encoding:"))) {
        for (; *s; s++)
            if (after(s, "chunked"))
                h->pieces = 1;
    } else if ((s = value(line, "content-length:")) && !h->pieces) {
        set_length(h, s);
    }
}

static void head_end(struct http *h)
{
    int status = h->info.status;
    if (status < 200) {         /* only says that there is more to come */
        h->info.status = 0;
        return;
    }
    if (h->moved && ((status >= 301 && status <= 303) || status == 307 ||
                     status == 308)) {
        if (h->hops++ == REDIRECTS) {
            host_fails(h, "it only sends us from one place to the next");
        } else if (h->wrong) {
            fail(h, url_is_https(h->wrong) ? sent_to_https : h->wrong);
        } else {
            hang_up(h);
            memcpy(h->info.url, h->next, URL_MAX);
            start(h);
        }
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
    for (; *s; s++) {
        char c = lower(*s);
        if (c >= '0' && c <= '9')
            c = (char)(c - '0');
        else if (c >= 'a' && c <= 'f')
            c = (char)(c - 'a' + 10);
        else
            break;
        if (n >> 24)
            break;              /* and then what follows is wrong */
        n = n << 4 | (unsigned)c;
    }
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
    int got = 0, looked = 0;
    for (;;) {
        if (h->state == DONE || h->state == FAILED) {
            if (got)
                return got;
            /* Only now, when the caller has done his work with all of it: for
             * the server, that is the end. */
            if (h->sock >= 0)
                close(h->sock);
            h->sock = -1;
            return h->state == DONE ? 0 : -1;
        }
        if (h->state < HEAD) {
            if (!reach(h))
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

unsigned http_wants(const struct http *h)
{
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
