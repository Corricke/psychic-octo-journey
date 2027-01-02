#include "server.h"
#include "inet.h"
#include "lib.h"
#include "screen.h"

/* A small web server for the files on the disk: see server.h. It takes care of
 * a few visitors at the same time, so that one who is slow or says nothing
 * doesn't keep the others waiting. */

#define PIECE      4096         /* CAN_WRITE promises room for that much */
#define PATH_LEN   (255 * 3 + 1)        /* 255 characters, as the kernel */
#define NAME_LEN   241          /* the longest name that the kernel shows */
#define HEAD_MAX   65536        /* of a request */
#define BEGIN      1024         /* the head of an answer is shorter, */
#define END        100          /* and so is the end of a page */
#define AT_ONCE    5            /* entries of a directory in one step */
#define PAGE       "/bin/server.html"
#define FOLDER     "/Downloads" /* where new files go, and nowhere else */

/* How long one can take to ask, and then to get the answer, with a second more
 * for each so many bytes of a file. And for how long nothing may happen before
 * others can have his place. */
#define ASK_TIME   (10 * SECOND)
#define SEND_TIME  (300 * SECOND)
#define SEND_RATE  16384
#define ASK_IDLE   (2 * SECOND)
#define SEND_IDLE  (20 * SECOND)

#define TEXT       "text/plain; charset=utf-8"
#define HTML       "text/html; charset=utf-8"
static const char pdf[] = "application/pdf";

static struct client {
    enum {
        FREE,
        ASKING,
        LOOKING,                /* for what he has asked for */
        SENDING,                /* a file, or the beginning of a page */
        LISTING,                /* a directory */
        NAMING,                 /* his new file */
        TAKING,                 /* it, or if `file` is -1, what nobody wants
                                 * any more: until he has sent all of it, he
                                 * doesn't read why */
    } state;
    int fd, file;               /* file: -1 for none */
    unsigned ip;
    unsigned since;             /* when he came, or had asked */
    unsigned moved;             /* when he last took or sent a piece */

    char line[3 * PATH_LEN + 32];       /* the first line of the request */
    int len, got_line;
    char field[80];             /* one of the others, or its beginning */
    int field_len;
    int ends;                   /* newlines in a row */
    unsigned head;              /* all bytes of it */
    enum { GET, HEAD, PUT } wants;
    int is_foreign;             /* he came by a name that isn't ours, */
    int is_led;                 /* or the page of another site led him here */
    int has_size, waits;        /* is that of his file known, and does he wait
                                 * until somebody wants it? */
    unsigned left;              /* still to come of it */
    char early[512];            /* what came with the request */
    unsigned early_len;

    char path[PATH_LEN];
    char name[NAME_LEN];        /* as his file should be called */
    int found;                  /* the part of path that is, or how many names
                                 * have been tried */
    int is_dir;                 /* what the found part leads to, */
    unsigned size;              /* and that of this file, or his */
    int is_like;                /* this has the name of the next part: */
    struct dir_entry e;
    unsigned pos;               /* in the directory */
} *clients;
static int places;              /* there are so many of them */
static int listener;
static struct server_news news;

static char *piece;             /* what is sent next, or has just come */
static int used;                /* bytes of it */

static const char failed[] = "500 Internal Server Error";
static const char full[] = "There isn't enough room for it on the disk.";
static const char not_saved[] = "It can't be saved in the folder Downloads.";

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
static const char *type_of(const char *path)
{
    static const char *const types[][2] = {
        { ".txt", TEXT }, { ".md", TEXT }, { ".c", TEXT }, { ".h", TEXT },
        { ".bas", TEXT }, { ".csv", TEXT }, { ".sheet", TEXT },
        { ".html", HTML }, { ".htm", HTML }, { ".pdf", pdf },
        { ".css", "text/css" }, { ".js", "text/javascript" },
        { ".png", "image/png" }, { ".jpg", "image/jpeg" },
        { ".jpeg", "image/jpeg" }, { ".gif", "image/gif" },
        { ".bmp", "image/bmp" },
    };
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++)
        if (same(ending_of(path), types[i][0]))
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

static const char *name_in(const char *path)
{
    const char *name = path;
    for (; *path; path++)
        if (*path == '/')
            name = path + 1;
    return name;
}

static void tell(const struct client *c, int what, const char *why)
{
    if (news.file)
        news.file(name_in(c->path), what, why);
}

/* ---- answers ------------------------------------------------------------ */

static void hang_up(struct client *c)
{
    static const char broken[] = "The connection was broken off.";
    if (c->file >= 0) {         /* so that isn't over yet */
        discard(c->file);
        if (c->state == TAKING)
            tell(c, HAS_NOT_COME, broken);
        else if (!c->is_dir)
            tell(c, WAS_NOT_TAKEN, broken);
    }
    close(c->fd);
    c->state = FREE;
}

/*
 * The beginning of an answer. The type is 0 if it isn't known. Other sites
 * shall not find out through somebody's browser what is here: they can't show
 * it or put it into their own pages.
 */
static void begin(struct client *c, const char *status, const char *type)
{
    for (char *s = c->line; *s; s++)    /* what they say isn't harmless */
        if (*s < ' ' || *s > '~')
            *s = '?';
    c->line[60] = '\0';
    if (news.answered)
        news.answered(c->ip, c->line, status);
    used = 0;
    add("HTTP/1.1 ");
    add(status);
    add("\r\nServer: OctoOS\r\nConnection: close\r\n"
        "X-Content-Type-Options: nosniff\r\nX-Frame-Options: SAMEORIGIN\r\n"
        "Cross-Origin-Resource-Policy: same-origin");
    if (type) {
        add("\r\nContent-Type: ");
        add(type);
    }
}

/* How much of his file came together with the request, and hasn't been looked
 * at yet? */
static unsigned came_early(struct client *c)
{
    unsigned n = c->early_len < c->left ? c->early_len : c->left;
    c->early_len = 0;
    return n;
}

static const char not_allowed[] = "405 Method Not Allowed";

/* All of a short answer: what has become of it, for people. */
static void answer(struct client *c, const char *status, const char *text)
{
    begin(c, status, TEXT);
    if (status == not_allowed)
        add("\r\nAllow: GET, HEAD, PUT");
    add("\r\nContent-Length: ");
    add_number((unsigned)strlen(text) + 1);
    add("\r\n\r\n");
    if (c->wants != HEAD) {
        add(text);
        add("\n");
    }
    write(c->fd, piece, used);
    if (c->file >= 0) {
        discard(c->file);
        c->file = -1;
    }
    c->state = TAKING;
    c->left -= came_early(c);
    if (!c->left)
        hang_up(c);
}

/* The same if it's about his new file, which doesn't come. */
static void refuse(struct client *c, const char *status, const char *why)
{
    tell(c, HAS_NOT_COME, why);
    answer(c, status, why);
}

/* ---- what is there ------------------------------------------------------ */

/* The beginning of a file. */
static void send_file(struct client *c)
{
    const char *type = type_of(c->path);
    int n = 0;

    if (c->wants != HEAD) {
        c->file = open(c->path, O_RDONLY);
        if (c->file < 0 || (n = read(c->file, piece + BEGIN, 1024)) < 0) {
            answer(c, failed, "It can't be read.");
            return;
        }
        if (!type)
            type = is_text(piece + BEGIN, n) ? TEXT
                                            : "application/octet-stream";
    }
    begin(c, "200 OK", type);
    /* A page may be from anywhere, and its scripts could read all files: so all
     * works in it but those. Browsers don't show a PDF in such a sandbox, and
     * its scripts have one anyway. */
    if (type != pdf)
        add("\r\nContent-Security-Policy: sandbox allow-same-origin "
            "allow-downloads allow-forms allow-popups");
    add("\r\nContent-Length: ");
    add_number(c->size);
    add("\r\n\r\n");
    memmove(piece + used, piece + BEGIN, (size_t)n);
    used += n;
    if (write(c->fd, piece, used) != used || c->wants == HEAD) {
        hang_up(c);
        return;
    }
    c->state = SENDING;
    tell(c, IS_TAKEN, 0);
}

static void send_piece(struct client *c)
{
    int n = read(c->file, piece, PIECE);
    if (n > 0 && write(c->fd, piece, n) == n)
        return;
    if (n == 0) {
        close(c->file);
        c->file = -1;
        if (c->is_dir) {        /* now what is in it */
            c->state = LISTING;
            return;
        }
        tell(c, WAS_TAKEN, 0);
    }
    hang_up(c);
}

/* The page for a directory. It begins like all of them: server.html has how it
 * looks, and what a browser has to do for it. */
static void send_page(struct client *c)
{
    begin(c, "200 OK", HTML);
    add("\r\n\r\n");
    if (write(c->fd, piece, used) != used || c->wants == HEAD) {
        hang_up(c);
        return;
    }
    c->file = open(PAGE, O_RDONLY);
    c->state = c->file < 0 ? LISTING : SENDING;
    c->pos = 0;
}

/* The next row of a directory. 0 at its end. */
static int add_row(struct client *c)
{
    struct dir_entry *e = &c->e;
    if (list_dir(*c->path ? c->path : "/", &c->pos, e) <= 0)
        return 0;
    /* As in OctoOS's own windows, where the trash has a place of its own. What
     * is in /bin is of no use elsewhere. */
    if (strcmp(e->name, ".") == 0 ||
        (!*c->path && (same(e->name, "bin") || same(e->name, "Trash"))))
        return 1;
    add("<tr><td><a href=\"/files");
    if (strcmp(e->name, "..") == 0) {
        char *last = (char *)name_in(c->path) - 1;
        *last = '\0';
        add_path(c->path);
        *last = '/';
    } else {
        add_path(c->path);
        add("/");
        add_path(e->name);
    }
    add(e->is_dir ? "/\">" : "\">");
    add_text(e->name);
    if (strcmp(e->name, "..") != 0)
        add(e->is_dir ? "/" : "");
    add("</a>");
    if (!e->is_dir) {
        add("<td>");
        add_number(e->size);
    }
    add("\n");
    return 1;
}

/* A few of them, and after the last the end of the page. */
static void send_rows(struct client *c)
{
    struct machine m;
    int more = 1;
    used = 0;
    /* The longest path and name there can be need nearly all of a piece. */
    for (int i = 0; more && i < AT_ONCE && used < 200; i++) {
        int before = used;
        more = add_row(c);
        if (used > PIECE - END)         /* too long to be asked for */
            used = before;
    }
    if (!more) {
        machine_info(&m);
        add("</td></tr><script>show(");
        add_number(m.disk_free);
        add(")</script>\n</table>\n");
    }
    if (write(c->fd, piece, used) != used || !more)
        hang_up(c);
}

/* ---- new files ---------------------------------------------------------- */

/* 0 if nothing has this path, 1 if something has, or -1 if that can't be found
 * out. Only the kernel knows all the names by which a file can be found. */
static int is_there(const char *path)
{
    struct dir_entry e;
    unsigned pos = 0;
    int fd = open(path, O_TRY);
    if (fd >= 0)
        close(fd);
    return fd >= 0 ? 1 : fd == E_MISSING ? 0
         : list_dir(path, &pos, &e) >= 0 ? 1 : -1;
}

/* Does another visitor bring a file that will have this path? */
static int is_coming(const char *path)
{
    for (struct client *c = clients; c < clients + places; c++)
        if (c->state == TAKING && c->file >= 0 && same(c->path, path))
            return 1;
    return 0;
}

static void finish(struct client *c)
{
    char text[NAME_LEN + 60];
    /* Somebody else may have made one of that name meanwhile. */
    int there = is_there(c->path);
    if (there) {
        refuse(c, there > 0 ? "409 Conflict" : failed, there > 0
               ? "There is something of that name already." : not_saved);
        return;
    }
    int saved = close(c->file) == 0;
    c->file = -1;
    if (!saved) {
        refuse(c, "507 Insufficient Storage", full);
        return;
    }
    snprintf(text, sizeof(text), "“%s” is in the folder Downloads now.",
             name_in(c->path));
    tell(c, HAS_COME, 0);
    answer(c, "201 Created", text);
}

/* The next bytes that he has sent. */
static void take(struct client *c, const char *data, unsigned n)
{
    if (n > c->left)
        n = c->left;
    c->left -= n;
    if (c->file >= 0)           /* if that fails, close will say so */
        write(c->file, data, (int)n);
    if (!c->left && c->file >= 0)
        finish(c);
    else if (!c->left)          /* he has had his answer */
        hang_up(c);
}

/* Try one name after the other for his file, "a.txt", "a 2.txt" and so on,
 * until there is nothing that has it. */
static void name_it(struct client *c)
{
    char number[12] = "", *name = c->path + sizeof(FOLDER), *end;
    size_t n;
    if (c->found++)
        snprintf(number, sizeof(number), " %d", c->found);
    n = strlen(number);
    snprintf(c->path, PATH_LEN, FOLDER "/%s", c->name);
    file_name(name, NAME_LEN - (int)n);
    end = (char *)ending_of(name);
    memmove(end + n, end, strlen(end) + 1);
    memcpy(end, number, n);

    int there = is_coming(c->path) ? 1 : is_there(c->path);
    if (there > 0 && c->found < 1000)
        return;
    if (there || (c->file = open(c->path, O_WRONLY)) < 0) {
        c->file = -1;
        refuse(c, failed, not_saved);
        return;
    }
    if (c->waits) {
        static const char go_on[] = "HTTP/1.1 100 Continue\r\n\r\n";
        write(c->fd, go_on, sizeof(go_on) - 1);
    }
    tell(c, IS_COMING, 0);
    c->state = TAKING;
    c->size = c->left;
    take(c, c->early, came_early(c));
}

/* ---- what he asks for --------------------------------------------------- */

/* The path has been looked for. */
static void decide(struct client *c, int found)
{
    if (c->wants == PUT) {
        /* That was the folder. If it can't be made, neither can the file. */
        if (!found)
            make_dir(FOLDER);
        c->state = NAMING;
        c->found = 0;
    } else if (!found) {
        answer(c, "404 Not Found", "There is nothing of that name here.");
    } else if (c->is_dir) {
        send_page(c);
    } else {
        send_file(c);
    }
}

/*
 * Look for the next name in the path, from / on. So .. finds nothing, and
 * neither does anything else that isn't in the list of a directory. The path
 * gets the names as they are on the disk. On one from Linux there can be two
 * that differ only in case: then the exact one counts.
 */
static void look(struct client *c)
{
    struct dir_entry next;
    char *slash = c->path + c->found, *name = slash + 1, *end = name;
    int more = 1;
    if (!*slash || !c->is_dir) {
        decide(c, !*slash);
        return;
    }
    if (!*name) {               /* just a / at the end */
        *slash = '\0';
        return;
    }
    while (*end && *end != '/')
        end++;
    char after = *end;
    *slash = *end = '\0';
    for (int i = 0; more && i < AT_ONCE; i++) {
        more = list_dir(c->found ? c->path : "/", &c->pos, &next) > 0;
        int exact = more && strcmp(next.name, name) == 0;
        if (exact || (more && !c->is_like && same(next.name, name))) {
            c->e = next;
            c->is_like = 1;
        }
        if (exact)
            more = 0;
    }
    *slash = '/';
    *end = after;
    if (more)
        return;
    if (!c->is_like || strcmp(c->e.name, ".") == 0 ||
        strcmp(c->e.name, "..") == 0) {
        decide(c, 0);
        return;
    }
    memcpy(name, c->e.name, (size_t)(end - name));
    c->is_dir = c->e.is_dir;
    c->size = c->e.size;
    c->found = (int)(end - c->path);
    c->is_like = 0;
    c->pos = 0;
}

/* Turn the address into a path, with %20 as a space, and without the /files
 * that all addresses in our pages begin with: on the computer around QEMU the
 * others can lead elsewhere. -1 if it is none, or one that nobody has a reason
 * to ask for. */
static int read_path(const char *s, struct client *c)
{
    char *path = c->path;
    int n = 0;
    if (*s != '/')
        return -1;
    for (; *s && *s != ' ' && *s != '?' && *s != '#'; s++) {
        int ch = (unsigned char)*s;
        if (ch == '%') {
            int high = hex_digit(s[1]);
            int low = high < 0 ? -1 : hex_digit(s[2]);
            if (low < 0)
                return -1;
            ch = high << 4 | low;
            s += 2;
        }
        if (!ch || n == PATH_LEN - 1)
            return -1;
        if ((ch < ' ' || ch == 0x7F || ch == '\\') && c->wants != PUT)
            return -1;
        if (ch == '/' && n && path[n - 1] == '/')
            continue;
        path[n++] = (char)ch;
    }
    path[n] = '\0';
    if (memcmp(path, "/files", 6) == 0 && (!path[6] || path[6] == '/'))
        memmove(path, path + 6, (size_t)(n - 5));
    return 0;
}

/* Is there room on the disk for his file, and for what others still bring? */
static int has_room(const struct client *me)
{
    struct machine m;
    unsigned need = 0;
    for (struct client *c = clients; c < clients + places; c++)
        if (c == me || (c->state == TAKING && c->file >= 0))
            need += c->left / 1024 + 1;
    machine_info(&m);
    return need <= m.disk_free;
}

/* The whole request is here. */
static void begin_work(struct client *c)
{
    const char *address = strchr(c->line, ' ');
    const char *end = address ? strchr(address + 1, ' ') : 0;
    c->wants = starts(c->line, "head ") ? HEAD : starts(c->line, "put ") ? PUT
             : GET;
    c->since = c->moved = ticks();
    if (c->wants == GET && memcmp(c->line, "GET ", 4) != 0) {
        answer(c, not_allowed, "Files can only be taken here, or put with PUT, "
               "as curl -T does.");
        return;
    }
    if (!end || memcmp(end, " HTTP/1.", 8) != 0 ||
        read_path(address + 1, c) < 0) {
        answer(c, "400 Bad Request", "There can't be such an address.");
        return;
    }
    if (c->is_foreign) {
        answer(c, "403 Forbidden", "OctoOS can't be reached by this name, only "
               "by localhost or the numbers of its address.");
        return;
    }
    /* What a browser does with a file tells the page that led it there whether
     * there is one. The first page here is always there. */
    if (c->is_led && *c->path && c->path[1]) {
        answer(c, "403 Forbidden",
               "Another site can only lead to the first page here, /files/.");
        return;
    }
    if (c->wants == PUT) {
        char *name = (char *)name_in(c->path);
        file_name(name, NAME_LEN);
        memcpy(c->name, name, strlen(name) + 1);
        if (!*name) {
            answer(c, "400 Bad Request",
                   "The address has to end with a name for the file.");
            return;
        }
        if (!c->has_size) {
            refuse(c, "411 Length Required",
                   "Its size has to be known first: send it from a file.");
            return;
        }
        if (!has_room(c)) {
            refuse(c, "507 Insufficient Storage", full);
            return;
        }
        memcpy(c->path, FOLDER, sizeof(FOLDER));
    } else {
        c->left = 0;
    }
    c->state = LOOKING;
    c->is_dir = 1;
}

/* What the line says, if it begins with this name, or null. */
static char *field(struct client *c, const char *name)
{
    char *s = (char *)starts(c->field, name);
    while (s && *s == ' ')
        s++;
    return s;
}

/*
 * One of the other lines. Somebody can have any name lead to this computer, and
 * then the scripts of his pages could read what is here, as if it was his. So
 * only localhost and numbers are ours. And browsers say whether the page of
 * another site asks, or has a link that leads here, except for a WebSocket: no
 * page of ours has one.
 */
static void look_at_field(struct client *c)
{
    char *s;
    c->field[c->field_len] = '\0';
    c->field_len = 0;
    if ((s = field(c, "host:"))) {
        char *port = strchr(s, ':');
        unsigned ip;
        if (port && *s != '[')
            *port = '\0';
        c->is_foreign |= *s != '[' && !same(s, "localhost") &&
                         !net_address(s, &ip);
    } else if ((s = field(c, "sec-fetch-site:"))) {
        c->is_led |= !same(s, "same-origin") && !same(s, "none");
    } else if (starts(c->field, "sec-websocket-key:")) {
        c->is_led = 1;
    } else if ((s = field(c, "content-length:"))) {
        c->has_size = *s != '\0';
        c->left = 0;
        for (; *s >= '0' && *s <= '9'; s++)     /* or more than any disk has */
            c->left = c->left > 400000000 ? 0xFFFFFFFF
                    : c->left * 10 + (unsigned)(*s - '0');
        if (*s)
            c->has_size = 0;
    } else if (starts(c->field, "expect:")) {
        c->waits = 1;
    }
}

/* Take what he has sent, which shouldn't be much more than his request. */
static void listen_to(struct client *c)
{
    int n = read(c->fd, piece, sizeof(c->early));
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
            if (c->got_line)
                look_at_field(c);
            c->got_line = 1;
            if (++c->ends == 2) {
                c->early_len = (unsigned)(n - i - 1);
                memcpy(c->early, piece + i + 1, c->early_len);
                begin_work(c);
                return;
            }
            continue;
        }
        c->ends = 0;
        if (c->got_line && c->field_len < (int)sizeof(c->field) - 1)
            c->field[c->field_len++] = ch;
        else if (!c->got_line && c->len < (int)sizeof(c->line) - 1)
            c->line[c->len++] = ch;
    }
    if (c->head > HEAD_MAX || c->len == (int)sizeof(c->line) - 1)
        answer(c, "431 Request Header Fields Too Large", "That is too long.");
}

/* ---- all of them -------------------------------------------------------- */

/* What has to happen before this one can go on. */
static unsigned waits_for(const struct client *c)
{
    switch (c->state) {
    case ASKING:
    case TAKING:
        return CAN_READ(c->fd);
    case SENDING:
    case LISTING:
        return CAN_WRITE(c->fd);
    default:
        return 0;
    }
}

static int needs_disk(const struct client *c)
{
    return c->state == LOOKING || c->state == NAMING;
}

/* That has happened. */
static void go_on(struct client *c)
{
    int n;
    c->moved = ticks();
    switch (c->state) {
    case FREE:
        break;
    case ASKING:
        listen_to(c);
        break;
    case LOOKING:
        look(c);
        break;
    case SENDING:
        send_piece(c);
        break;
    case LISTING:
        send_rows(c);
        break;
    case NAMING:
        name_it(c);
        break;
    case TAKING:
        n = read(c->fd, piece, PIECE);
        if (n <= 0)
            hang_up(c);
        else
            take(c, piece, (unsigned)n);
    }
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
         : c->state != FREE && is_over(c->moved, SEND_IDLE, now);
}

/* Has he had all of his time? */
static int is_too_slow(const struct client *c, unsigned now)
{
    int more = (int)(c->size / SEND_RATE) * SECOND;
    return c->state == ASKING ? is_over(c->since, ASK_TIME, now)
         : c->state != FREE && is_over(c->since, SEND_TIME + more, now);
}

/* A new visitor, in the place of somebody who has to leave, if need be. */
static int let_in(struct client *place)
{
    unsigned ip;
    int fd = net_accept(listener, &ip);
    if (fd < 0)
        return fd;
    if (place->state != FREE)
        hang_up(place);
    memset(place, 0, sizeof(*place));
    place->fd = fd;
    place->file = -1;
    place->ip = ip;
    place->since = ticks();
    place->state = ASKING;
    return 0;
}

int server_step(unsigned wait)
{
    static int no_room;         /* there was none for somebody new */
    unsigned want = 0, now = ticks();
    struct client *place = 0;   /* for a new one */
    for (struct client *c = clients; c < clients + places; c++) {
        if (c->state == FREE && !place)
            place = c;
        want |= waits_for(c);
        if (needs_disk(c))
            wait = 0;
    }
    for (struct client *c = clients; !place && c < clients + places; c++)
        if (is_idle(c, now))
            place = c;
    if (place && !no_room)      /* else let them wait */
        want |= CAN_READ(listener);

    int got = net_wait(want, wait), done = 0;
    if (got < 0)
        return got;
    unsigned ready = (unsigned)got;
    now = ticks();

    no_room = 0;
    if (ready & CAN_READ(listener) && !(ready & waits_for(place))) {
        int rc = let_in(place);
        if (rc == NET_NO_ROOM)
            no_room = 1;        /* look after the others first */
        else if (rc < 0 && rc != NET_NOT_YET)   /* he has hung up again */
            return rc;
    }

    /* The time is checked after the work, and against that before it: the disk
     * can take longer than they have, and it isn't their fault. */
    for (struct client *c = clients; c < clients + places; c++) {
        if (ready & waits_for(c) || needs_disk(c)) {
            go_on(c);
            done = 1;
        }
        if (is_too_slow(c, now))
            hang_up(c);
    }
    return done;
}

/* Could the program open so many more files? Web can have most of them. */
static int can_open(int n)
{
    int fds[16], i = 0;
    while (i < n && (fds[i] = open(PAGE, O_TRY)) >= 0)
        i++;
    int can = i == n || fds[i] == E_MISSING;    /* then nobody knows */
    while (i > 0)
        close(fds[--i]);
    return can;
}

int server_open(int port, int visitors, const struct server_news *n)
{
    /* Or visitors would get an error instead of their files. */
    if (!can_open(SERVER_FILES(visitors) + 1))
        return NET_NO_ROOM;
    listener = net_listen((unsigned)port);
    if (listener < 0)
        return listener;
    size_t size = (size_t)visitors * sizeof(*clients);
    clients = malloc(size);
    piece = malloc(PIECE);
    if (!clients || !piece) {
        server_close();
        return NET_NO_ROOM;
    }
    memset(clients, 0, size);
    places = visitors;
    news = *n;
    return 0;
}

void server_close(void)
{
    for (struct client *c = clients; c < clients + places; c++)
        if (c->state != FREE)
            hang_up(c);
    close(listener);
    free(clients);
    free(piece);
    clients = 0;
    piece = 0;
    places = 0;
}

/* The port of the computer around QEMU that leads to our port 80. "make run" and
 * the container write it down each time they start; else it's the usual one. */
static int port_outside(void)
{
    char text[8] = "", *end;
    int fd = open("/bin/web-port", O_TRY);
    if (fd < 0)
        return 8080;
    read(fd, text, sizeof(text) - 1);
    close(fd);
    if ((end = strchr(text, '\n')))
        *end = '\0';
    return parse_count(text);
}

int server_address(char text[48], int port)
{
    struct net_info info;
    char ip[16], number[12] = "";
    int outside = 1;
    net_info(&info);
    if (info.ip == 0x0A00020F && port == 80 &&
        (outside = port_outside()) > 0) {
        snprintf(text, 48, "http://localhost:%d/files/", outside);
        return 1;
    }
    if (port != 80)
        snprintf(number, sizeof(number), ":%d", port);
    snprintf(text, 48, "http://%s%s/files/", net_text(info.ip, ip), number);
    return outside > 0;
}
