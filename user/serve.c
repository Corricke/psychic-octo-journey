#include "lib.h"
#include "inet.h"

/* serve [port]: a tiny web server that shows the files on the disk, and
 * can't change any. It takes care of a few clients at the same time, so
 * that one that is slow or says nothing doesn't keep the others waiting. */

#define CLIENTS    5            /* two descriptors each; there are 16 */
#define PIECE      4096         /* CAN_WRITE promises room for that much */
#define PATH_LEN   (255 * 3 + 1)        /* 255 characters, as the kernel */
#define HEAD_MAX   65536        /* of a request */

/* The kernel has a file in its memory as long as it is open, and others need
 * that too. So the files that are sent at the same time have this many bytes
 * together, not counting small ones. A bigger one is sent alone. */
#define OPEN_MAX   (3 * 1024 * 1024)
#define SMALL      (64 * 1024)

/* How long one can take to ask, and then to get the answer. And for how long
 * nothing may happen before others can have his place, or his memory. */
#define ASK_TIME   (10 * SECOND)
#define SEND_TIME  (300 * SECOND)
#define ASK_IDLE   (2 * SECOND)
#define SEND_IDLE  (20 * SECOND)

#define TEXT       "text/plain; charset=utf-8"
#define HTML       "text/html; charset=utf-8"

static struct client {
    enum {
        FREE,
        ASKING,
        WAITING,                /* for a file, until it's his turn */
        SENDING,                /* a file */
        LISTING,                /* a directory */
    } state;
    int fd, file;               /* file: -1 for none */
    unsigned ip;
    unsigned since;             /* in this state */
    unsigned moved;             /* when he last took a piece */
    char line[3 * PATH_LEN];    /* the first line of the request */
    int len, got_line;
    int ends;                   /* newlines in a row */
    unsigned head;              /* all bytes of it */
    char path[PATH_LEN];
    unsigned size;              /* of the file */
    unsigned number;            /* of his request */
    unsigned pos;               /* in the directory */
} clients[CLIENTS];

static char piece[PIECE];
static int used;                /* bytes of it */

static void add(const char *s)
{
    for (; *s && used < PIECE; s++)
        piece[used++] = *s;
}

static void add_number(unsigned n)
{
    char digits[12];
    add(uint_text(digits + sizeof(digits), n, 10));
}

/* Text in a page: < and the like mean something there. */
static void add_text(const char *s)
{
    for (; *s; s++) {
        char c[2] = { *s, '\0' };
        add(*s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;"
            : *s == '"' ? "&quot;" : c);
    }
}

/* A path in an address, where only some characters stay as they are. */
static void add_path(const char *s)
{
    for (; *s; s++) {
        unsigned char u = (unsigned char)*s;
        char c[4] = { *s, '\0' };
        if (!(u >= '0' && u <= '9') && !(u >= 'a' && u <= 'z') &&
            !(u >= 'A' && u <= 'Z') && !strchr("/-._~", *s)) {
            c[0] = '%';
            c[1] = "0123456789ABCDEF"[u >> 4];
            c[2] = "0123456789ABCDEF"[u & 15];
            c[3] = '\0';
        }
        add(c);
    }
}

/* Is that the same name, but for the case of its letters? Then it has as
 * many bytes, too. */
static int same(const char *a, const char *b)
{
    unsigned c, d;
    int n;
    while (*a && (n = utf8_get(a, 4, &c)) && utf8_get(b, 4, &d) == n &&
           utf8_small(c) == utf8_small(d))
        a += n, b += n;
    return !*a && !*b;
}

/* What browsers want to know to show a file instead of saving it. 0 if the
 * name doesn't tell. */
static const char *type_of(const char *name)
{
    static const char *const types[][2] = {
        { "txt", TEXT }, { "md", TEXT }, { "c", TEXT }, { "h", TEXT },
        { "html", HTML }, { "htm", HTML },
        { "css", "text/css" }, { "js", "text/javascript" },
        { "png", "image/png" }, { "jpg", "image/jpeg" },
        { "gif", "image/gif" },
    };
    const char *end = "";
    for (const char *s = name; *s; s++)
        if (*s == '.')
            end = s + 1;
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        if (same(end, types[i][0]))
            return types[i][1];
    return 0;
}

/* Does a file that begins like this have text in it? The last character may
 * be cut off. */
static int is_text(const char *s, int n)
{
    unsigned c;
    for (int i = 0, len; i < n; i += len) {
        len = utf8_get(s + i, (unsigned)(n - i), &c);
        if (!len)
            return n - i <= utf8_rest((unsigned char)s[i]);
        if (c < ' ' && c != '\t' && c != '\n' && c != '\r')
            return 0;
    }
    return 1;
}

static void hang_up(struct client *c)
{
    if (c->file >= 0)
        close(c->file);
    close(c->fd);
    c->state = FREE;
}

/* The beginning of an answer, and a line on the screen about it. The type is
 * 0 if it isn't known. */
static void begin(struct client *c, const char *status, const char *type)
{
    char ip[16];
    for (char *s = c->line; *s; s++)    /* what they say isn't harmless */
        if (*s < ' ' || *s > '~')
            *s = '?';
    c->line[60] = '\0';
    printf("%s  %s  %s\n", net_text(c->ip, ip), c->line, status);
    used = 0;
    add("HTTP/1.1 ");
    add(status);
    add("\r\nServer: OctoOS\r\nConnection: close\r\n"
        "X-Content-Type-Options: nosniff");
    if (type) {
        add("\r\nContent-Type: ");
        add(type);
    }
}

/* Refuse, in a few words. */
static void refuse(struct client *c, const char *status, const char *more)
{
    begin(c, status, TEXT);
    add(more);
    add("\r\nContent-Length: ");
    add_number((unsigned)strlen(status) + 1);
    add("\r\n\r\n");
    add(status);
    add("\n");
    write(c->fd, piece, used);
    hang_up(c);
}

static int hex(char c)
{
    c = lower(c);
    return c >= '0' && c <= '9' ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Turn the address into a path, with %20 as a space. -1 if it is none, or
 * one that nobody has a reason to ask for. */
static int read_path(const char *s, char *path)
{
    int n = 0;
    if (*s != '/')
        return -1;
    for (; *s && *s != ' ' && *s != '?' && *s != '#'; s++) {
        int c = (unsigned char)*s;
        if (c == '%') {
            int high = hex(s[1]), low = high < 0 ? -1 : hex(s[2]);
            if (low < 0)
                return -1;
            c = high << 4 | low;
            s += 2;
        }
        if (c < ' ' || c == 0x7F || c == '\\' || n == PATH_LEN - 1)
            return -1;
        if (c == '/' && n && path[n - 1] == '/')
            continue;
        path[n++] = (char)c;
    }
    path[n] = '\0';
    return 0;
}

/* Look for a name in a directory. On a disk from Linux there can be two that
 * differ only in case: then the exact one counts. -1 if there is none. */
static int find_name(const char *dir, const char *name, struct dir_entry *e)
{
    struct dir_entry next;
    unsigned pos = 0;
    int found = 0;
    while (list_dir(dir, &pos, &next) > 0) {
        int exact = strcmp(next.name, name) == 0;
        if (exact || (!found && same(next.name, name))) {
            *e = next;
            found = 1;
        }
        if (exact)
            break;
    }
    return found ? 0 : -1;
}

/* Look for a path, one name after the other from / on. So .. finds nothing,
 * and neither does anything else that isn't in the list of a directory. path
 * gets the names as they are on the disk. -1 if there is no such thing. */
static int find(char *path, struct dir_entry *e)
{
    char name[PATH_LEN];
    int n = 0;                  /* the part of path that is found */
    e->is_dir = 1;
    while (path[n]) {
        int len = 0, end;
        while (path[n + 1 + len] && path[n + 1 + len] != '/')
            len++;
        end = n + 1 + len;
        if (!e->is_dir)
            return -1;
        if (!len) {             /* just a / at the end */
            path[n] = '\0';
            break;
        }
        memcpy(name, path + n + 1, (size_t)len);
        name[len] = '\0';
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            return -1;

        path[n] = '\0';         /* it was a / */
        if (find_name(n ? path : "/", name, e) < 0)
            return -1;
        path[n] = '/';
        memcpy(path + n + 1, e->name, (size_t)len);
        n = end;
    }
    return 0;
}

/* Can he have his file now? Whoever has asked first gets his first, so that
 * nobody waits for ever, not even for a file that has to go alone. */
static int his_turn(const struct client *c)
{
    unsigned sent = 0;          /* bytes of those that are being sent */
    if (c->size <= SMALL)
        return 1;
    for (const struct client *o = clients; o < clients + CLIENTS; o++) {
        if (o->size <= SMALL)
            continue;
        if (o->state == WAITING && o->number < c->number)
            return 0;
        if (o->state == SENDING)
            sent += o->size;
    }
    return !sent || sent + c->size <= OPEN_MAX;
}

/* The beginning of a file. */
static void send_file(struct client *c, unsigned size, int only_head)
{
    const char *type = type_of(c->path);
    char first[1024];
    int n = 0;

    /* It is read as a whole here, which takes time and memory. For the head
     * alone that would be a waste. */
    if (!only_head) {
        c->file = open(c->path, O_RDONLY);
        if (c->file < 0 || (n = read(c->file, first, sizeof(first))) < 0) {
            refuse(c, "500 Internal Server Error", "");
            return;
        }
        if (!type)
            type = is_text(first, n) ? TEXT : "application/octet-stream";
    }
    begin(c, "200 OK", type);
    add("\r\nContent-Length: ");
    add_number(size);
    add("\r\n\r\n");
    memcpy(piece + used, first, (size_t)n);
    used += n;
    c->state = SENDING;
}

/* The whole request is here, and the client WAITING. That's what he stays if
 * it isn't his turn yet: then this has to be called again when it is. */
static void answer(struct client *c)
{
    struct dir_entry e;
    const char *address = c->line + 4;
    int only_head = 0;

    if (memcmp(c->line, "HEAD ", 5) == 0) {
        only_head = 1;
        address++;
    } else if (memcmp(c->line, "GET ", 4) != 0) {
        refuse(c, "405 Method Not Allowed", "\r\nAllow: GET, HEAD");
        return;
    }
    const char *space = strchr(address, ' ');
    if (!space || memcmp(space, " HTTP/1.", 8) != 0 ||
        read_path(address, c->path) < 0) {
        refuse(c, "400 Bad Request", "");
        return;
    }
    if (find(c->path, &e) < 0) {
        refuse(c, "404 Not Found", "");
        return;
    }

    if (e.is_dir) {
        begin(c, "200 OK", HTML);
        add("\r\n\r\n<!DOCTYPE html>\n<title>OctoOS</title>\n<h1>");
        add_text(*c->path ? c->path : "/");
        add("</h1>\n<table>\n");
        c->state = LISTING;
        c->pos = 0;
    } else {
        c->size = only_head ? 0 : e.size;
        if (!his_turn(c))
            return;
        send_file(c, e.size, only_head);
        if (c->state != SENDING)
            return;
    }
    c->since = c->moved = ticks();
    if (write(c->fd, piece, used) != used || only_head)
        hang_up(c);
}

/* Take what a client has sent. Only the first line matters. */
static void listen_to(struct client *c)
{
    static unsigned requests;
    int n = read(c->fd, piece, sizeof(piece));
    if (n <= 0) {               /* gone, or never wanted anything */
        hang_up(c);
        return;
    }
    c->head += (unsigned)n;
    for (int i = 0; i < n; i++) {
        char ch = piece[i];
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            c->got_line = 1;
            if (++c->ends == 2) {
                c->state = WAITING;
                c->number = ++requests;
                answer(c);
                return;
            }
            continue;
        }
        c->ends = 0;
        if (!c->got_line && c->len < (int)sizeof(c->line) - 1)
            c->line[c->len++] = ch;
    }
    if (c->head > HEAD_MAX || c->len == (int)sizeof(c->line) - 1)
        refuse(c, "431 Request Header Fields Too Large", "");
}

/* The next row of a directory, or its end. */
static void send_row(struct client *c)
{
    struct dir_entry e;
    int rc = list_dir(*c->path ? c->path : "/", &c->pos, &e);
    if (rc > 0 && strcmp(e.name, ".") == 0)
        return;
    used = 0;
    if (rc > 0) {
        add("<tr><td><a href=\"");
        if (strcmp(e.name, "..") == 0) {
            char up[PATH_LEN];
            int n = (int)strlen(c->path);
            while (n && c->path[--n] != '/')
                ;
            memcpy(up, c->path, (size_t)n);
            up[n] = '\0';
            add_path(up);
        } else {
            add_path(c->path);
            add("/");
            add_path(e.name);
        }
        add(e.is_dir ? "/\">" : "\">");
        add_text(e.name);
        add(e.is_dir ? "/</a>" : "</a><td align=right>");
        if (!e.is_dir)
            add_number(e.size);
        add("\n");
    } else {
        add("</table>\n");
    }
    if (used == PIECE)          /* then its path is too long to be asked for */
        used = 0;
    if (write(c->fd, piece, used) != used || rc <= 0)
        hang_up(c);
}

static void send_piece(struct client *c)
{
    int n = read(c->file, piece, sizeof(piece));
    if (n <= 0 || write(c->fd, piece, n) != n)
        hang_up(c);
}

/* What has to happen before this client can go on. */
static unsigned waits_for(const struct client *c)
{
    return c->state == FREE ? 0
         : c->state <= WAITING ? CAN_READ(c->fd) : CAN_WRITE(c->fd);
}

/* That has happened. */
static void go_on(struct client *c)
{
    c->moved = ticks();
    if (c->state == ASKING)
        listen_to(c);
    else if (c->state == SENDING)
        send_piece(c);
    else if (c->state == LISTING)
        send_row(c);
    else if (read(c->fd, piece, sizeof(piece)) <= 0)
        hang_up(c);             /* he doesn't want his file any more */
}

/* Was `since` more than `limit` ticks before `now`? It can also be later. */
static int is_over(unsigned since, int limit, unsigned now)
{
    return (int)(now - since) > limit;
}

/* Some browsers connect long before they ask for something, and some people
 * don't take what they have asked for. That mustn't keep others out. */
static int is_idle(const struct client *c, unsigned now)
{
    return c->state == ASKING ? is_over(c->since, ASK_IDLE, now)
         : c->state > WAITING && is_over(c->moved, SEND_IDLE, now);
}

/* Has he had all of his time? It's shorter if others need his memory. */
static int is_too_slow(const struct client *c, unsigned now, int needed)
{
    return c->state == ASKING ? is_over(c->since, ASK_TIME, now)
         : c->state > WAITING && (is_over(c->since, SEND_TIME, now) ||
              (needed && c->size > SMALL && is_idle(c, now)));
}

/* Serve until something goes wrong, and return what. */
static int serve(int listener)
{
    int full = 0;               /* was there no memory for a new one? */
    for (;;) {
        unsigned want = 0, now = ticks();
        struct client *place = 0;       /* for a new one */
        int needed = 0;                 /* does somebody wait for memory? */
        for (struct client *c = clients; c < clients + CLIENTS; c++) {
            if (c->state == WAITING && his_turn(c))
                answer(c);
            if (c->state == FREE && !place)
                place = c;
            needed |= c->state == WAITING;
            want |= waits_for(c);
        }
        for (struct client *c = clients; !place && c < clients + CLIENTS; c++)
            if (is_idle(c, now))
                place = c;
        if (place && !full)     /* else let them wait */
            want |= CAN_READ(listener);

        int got = net_wait(want, SECOND);
        if (got < 0)
            return got;
        unsigned ready = (unsigned)got;
        now = ticks();

        full = 0;
        if (ready & CAN_READ(listener) && !(ready & waits_for(place))) {
            unsigned ip;
            int fd = net_accept(listener, &ip);
            if (fd == NET_NO_ROOM) {
                full = 1;       /* look after the others first */
            } else if (fd >= 0) {
                if (place->state != FREE)
                    hang_up(place);
                memset(place, 0, sizeof(*place));
                place->fd = fd;
                place->file = -1;
                place->ip = ip;
                place->since = ticks();
                place->state = ASKING;
            } else if (fd != NET_NOT_YET) {     /* he has hung up again */
                return fd;
            }
        }

        /* The time is checked after the work, and against that before it: the
         * disk can take longer than they have, and it isn't their fault. */
        for (struct client *c = clients; c < clients + CLIENTS; c++) {
            if (ready & waits_for(c))
                go_on(c);
            if (is_too_slow(c, now, needed))
                hang_up(c);
        }
    }
}

int main(const char *args)
{
    char word[ARGS_MAX], ip[16];
    struct net_info info;
    unsigned port = 80;

    args = next_word(args, word, sizeof(word));
    if (args && *word) {
        port = 0;
        for (const char *s = word; *s; s++)
            port = *s >= '0' && *s <= '9' && port < 65536
                ? port * 10 + (unsigned)(*s - '0') : 65536;
    }
    if (!args || *args || !port || port > 65535) {
        fdprintf(2, "usage: serve [port]   (normally 80)\n");
        return 1;
    }

    /* If the network takes our address back, there may be a new one. */
    for (;;) {
        int rc = net_start(), listener = 0;
        if (rc == 0)
            rc = listener = net_listen(port);
        if (rc < 0) {
            fdprintf(2, "serve: %s\n", net_error(rc));
            return 1;
        }
        net_info(&info);
        printf("the files are at http://%s", net_text(info.ip, ip));
        if (port != 80)
            printf(":%u", port);
        /* conmode says whether we are in front, where the keys go. */
        printf("/ now, until you %s\n",
               conmode(0) < 0 ? "stop serve with kill" : "press Ctrl-C");
        rc = serve(listener);
        for (struct client *c = clients; c < clients + CLIENTS; c++)
            if (c->state != FREE)
                hang_up(c);
        close(listener);
        fdprintf(2, "serve: %s\n", net_error(rc));
        if (rc != NET_LOST)
            return 1;
    }
}
