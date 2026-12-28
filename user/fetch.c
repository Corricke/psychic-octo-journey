#include "lib.h"
#include "inet.h"

/* fetch URL [FILE]: get something from a web server and print it, or save
 * it in a file. */

#define SECOND    100           /* in ticks */
#define PATIENCE  (30 * SECOND) /* without a single byte */
#define LIMIT     (1024 * 1024) /* the kernel saves no larger file */
#define CHUNK     65536         /* how much memory to ask for at a time */
#define REDIRECTS 5
#define HEAD_MAX  65536         /* of what comes before the data */
#define PATH_LEN  2048

static struct url {
    char host[256];
    unsigned port;
    char path[PATH_LEN];        /* with everything after it, from / on */
} url;

static int sock = -1;
static char in[16384];
static int in_pos, in_len;
static unsigned head;           /* bytes of lines before the data */

static const char *file;        /* or 0 to print it */
static char *data;              /* what goes into the file */
static unsigned size, room;
static unsigned total;          /* how much there will be, 0 if unknown */
static unsigned began;          /* when the data did, 0 if not yet */
static int shown;

static void end_progress(void)
{
    if (shown)
        fdprintf(2, "\r\x1b[K");
    shown = 0;
}

static void fail(const char *what, const char *why)
{
    end_progress();
    fdprintf(2, "fetch: %s%s%s\n", what, *what && *why ? ": " : "", why);
    exit(1);
}

/* What a server says goes to the screen only without control characters. */
static char *clean(char *s)
{
    for (char *p = s; *p; p++)
        if (*p < ' ' || *p > '~')
            *p = '?';
    return s;
}

/* ---- addresses --------------------------------------------------------- */

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* If s begins with this, in any case, what follows it, else 0. */
static const char *after(const char *s, const char *start)
{
    while (*start)
        if (lower(*s++) != *start++)
            return 0;
    return s;
}

/* Put s behind the first n characters of the path. What can't be in an
 * address is written as %20 and the like; what follows a # isn't sent. */
static void set_path(int n, const char *s)
{
    for (; *s && *s != '#'; s++) {
        unsigned char c = (unsigned char)*s;
        if (n + 4 > PATH_LEN)
            fail("the address is too long", "");
        if (c > ' ' && c < 0x7F) {
            url.path[n++] = (char)c;
        } else {
            url.path[n++] = '%';
            url.path[n++] = "0123456789ABCDEF"[c >> 4];
            url.path[n++] = "0123456789ABCDEF"[c & 15];
        }
    }
    url.path[n] = '\0';
}

/* s is what follows the // in an address. */
static void set_host(const char *s)
{
    int n = 0;
    for (; *s && !strchr("/?#:", *s); s++) {
        char c = lower(*s);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '.' || c == '_') || n == sizeof(url.host) - 1)
            fail("bad host name in the address", "");
        url.host[n++] = c;
    }
    url.host[n] = '\0';
    if (!n)
        fail("no host name in the address", "");
    url.port = 80;
    if (*s == ':') {
        unsigned port = 0;
        for (s++; *s >= '0' && *s <= '9' && port < 65536; s++)
            port = port * 10 + (unsigned)(*s - '0');
        if (!port || port > 65535 || (*s && !strchr("/?#", *s)))
            fail("bad port in the address", "");
        url.port = port;
    }
    url.path[0] = '/';
    set_path(*s != '/', s);
}

/* Is there a word and a colon, like mailto: ? But localhost:80 is a host. */
static int other_scheme(const char *s)
{
    int n = 0;
    while ((lower(s[n]) >= 'a' && lower(s[n]) <= 'z') || s[n] == '+')
        n++;
    return n && s[n] == ':' && !(s[n + 1] >= '0' && s[n + 1] <= '9');
}

/* The address that was typed, or that a server sends us on to. The second
 * kind can leave out what stays the same. */
static void set_url(const char *s, int moved)
{
    const char *rest = after(s, "http://");
    if (rest) {
        set_host(rest);
    } else if (after(s, "https:")) {
        fail(moved ? "the server wants https" : "https",
             "OctoOS can only do http, without encryption");
    } else if (other_scheme(s)) {
        fail("only addresses with http:// work", "");
    } else if (!moved) {
        set_host(s);
    } else if (s[0] == '/' && s[1] == '/') {
        set_host(s + 2);
    } else {
        int n = 0;
        if (*s != '/') {        /* beside the old one */
            int end = 0;
            for (; url.path[end] && url.path[end] != '?'; end++)
                if (url.path[end] == '/')
                    n = end + 1;
            if (*s == '?')
                n = end;
        }
        set_path(n, s);
    }
}

/* ---- the server -------------------------------------------------------- */

static void show_progress(void)
{
    static unsigned last;
    unsigned now = ticks();
    if (!file || !began || now - began < SECOND || now - last < SECOND / 2)
        return;
    last = now;
    shown = 1;
    if (total)
        fdprintf(2, "\r%u of %u KiB ", size / 1024, total / 1024);
    else
        fdprintf(2, "\r%u KiB ", size / 1024);
}

/* Get more into the empty buffer. 0 at the end. */
static int fill(void)
{
    unsigned start = ticks();
    while (!net_wait(CAN_READ(sock), SECOND)) {
        if (ticks() - start > PATIENCE)
            fail(url.host, "it has stopped answering");
        show_progress();
    }
    in_pos = 0;
    in_len = read(sock, in, sizeof(in));
    if (in_len < 0)
        fail(url.host, net_error(in_len));
    return in_len;
}

/* The next line of the head, without its end. What doesn't fit is left out.
 * -1 if there is none. */
static int head_line(char *line, int max)
{
    int n = 0;
    for (;;) {
        if (in_pos == in_len && !fill())
            return -1;
        char c = in[in_pos++];
        if (++head > HEAD_MAX)
            fail(url.host, "its answer makes no sense");
        if (c == '\n')
            break;
        if (n < max - 1)
            line[n++] = c;
    }
    if (n && line[n - 1] == '\r')
        n--;
    line[n] = '\0';
    return n;
}

static void too_big(void)
{
    fail("", "too big: a file can have 1 MiB at most");
}

/* Take the next n bytes from the server, or if n is -1 all there are. */
static void copy(unsigned n)
{
    while (n) {
        if (in_pos == in_len && !fill()) {
            if (n == 0u - 1)
                return;
            fail(url.host, "the connection ended too early");
        }
        unsigned part = (unsigned)(in_len - in_pos);
        if (part > n)
            part = n;
        if (!file) {
            /* If nobody wants it any more, that is no error of ours. */
            if (write(1, in + in_pos, (int)part) != (int)part)
                exit(1);
        } else {
            while (size + part > room) {
                if (size + part > LIMIT)
                    too_big();
                if (sbrk(CHUNK) == (void *)-1)
                    fail("out of memory", "");
                room += CHUNK;
            }
            memcpy(data + size, in + in_pos, part);
            size += part;
            show_progress();
        }
        in_pos += (int)part;
        if (n != 0u - 1)
            n -= part;
    }
}

/* The data in pieces, each with its length before it. */
static void copy_chunks(void)
{
    char line[64];
    for (;;) {
        unsigned n = 0;
        head = 0;
        if (head_line(line, sizeof(line)) < 0)
            fail(url.host, "the connection ended too early");
        const char *s = line;
        for (; *s; s++) {
            char c = lower(*s);
            if (c >= '0' && c <= '9')
                c = (char)(c - '0');
            else if (c >= 'a' && c <= 'f')
                c = (char)(c - 'a' + 10);
            else
                break;
            if (n >> 24)
                fail(url.host, "its answer makes no sense");
            n = n << 4 | (unsigned)c;
        }
        if (s == line || (*s && *s != ';' && *s != ' '))
            fail(url.host, "its answer makes no sense");
        if (!n)
            return;
        copy(n);
        if (head_line(line, sizeof(line)) != 0)
            fail(url.host, "its answer makes no sense");
    }
}

static void ask(void)
{
    static char request[PATH_LEN + 512];
    char port[8] = "", *p = request;
    unsigned ip;
    int rc = net_lookup(url.host, &ip);
    if (rc == 0)
        rc = sock = net_connect(ip, url.port);
    if (rc < 0)
        fail(url.host, net_error(rc));

    if (url.port != 80) {
        char digits[8];
        int n = 0, i = 1;
        for (unsigned v = url.port; v; v /= 10)
            digits[n++] = (char)('0' + v % 10);
        port[0] = ':';
        while (n)
            port[i++] = digits[--n];
        port[i] = '\0';
    }
    const char *const parts[] = {
        "GET ", url.path, " HTTP/1.1\r\nHost: ", url.host, port,
        "\r\nUser-Agent: OctoOS\r\nAccept: */*\r\n"
        "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
    };
    for (unsigned i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        size_t n = strlen(parts[i]);
        memcpy(p, parts[i], n);
        p += n;
    }
    rc = write(sock, request, (int)(p - request));
    if (rc < 0)
        fail(url.host, net_error(rc));
    in_pos = in_len = 0;
    head = 0;
}

/* The number after Content-Length: and nothing else. More than 4 GB count
 * as that many. */
static unsigned parse_length(const char *s)
{
    unsigned n = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    const char *start = s;
    for (; *s >= '0' && *s <= '9'; s++)
        n = n < 400000000 ? n * 10 + (unsigned)(*s - '0') : 0u - 16;
    if (s == start || (*s && *s != ' ' && *s != '\t'))
        fail(url.host, "its answer makes no sense");
    return n;
}

/* Read the head of the answer. Returns 1 if we have to go on elsewhere,
 * else 0, and in *length how much data follows: -1 for all there is, -2
 * for chunks. */
static int read_head(unsigned *length)
{
    static char line[PATH_LEN], to[PATH_LEN];
    int status;

    do {                        /* 1xx only says that there is more to come */
        char reason[80];
        if (head_line(line, sizeof(line)) < 0)
            fail(url.host, "it hung up without an answer");
        const char *s = after(line, "http/1.");
        if (!s || s[0] < '0' || s[0] > '9' || s[1] != ' ')
            fail(url.host, "that is not a web server");
        status = 0;
        for (s += 2; *s >= '0' && *s <= '9' && status < 1000; s++)
            status = status * 10 + (*s - '0');
        if (status < 100 || status > 999)
            fail(url.host, "that is not a web server");
        int n = 0;
        for (s = line + 9; *s && n < 79; s++)
            reason[n++] = *s;
        reason[n] = '\0';

        *length = 0u - 1;
        *to = '\0';
        while ((n = head_line(line, sizeof(line))) > 0) {
            if ((s = after(line, "location:"))) {
                if (n == PATH_LEN - 1)
                    fail("the address is too long", "");
                while (*s == ' ' || *s == '\t')
                    s++;
                memcpy(to, s, strlen(s) + 1);
            } else if ((s = after(line, "transfer-encoding:"))) {
                for (; *s; s++)
                    if (after(s, "chunked"))
                        *length = 0u - 2;
            } else if ((s = after(line, "content-length:")) &&
                       *length != 0u - 2) {
                *length = parse_length(s);
            }
        }
        if (n < 0)
            fail(url.host, "it hung up in the middle of its answer");
        if (status >= 300 &&
            !(*to && (status <= 303 || status == 307 || status == 308)))
            fail(url.host, clean(reason));
    } while (status < 200);

    if (status < 300)
        return 0;
    set_url(to, 1);
    return 1;
}

int main(const char *args)
{
    char address[ARGS_MAX], name[ARGS_MAX];
    const char *rest = next_word(args, address, sizeof(address));
    if (rest)
        rest = next_word(rest, name, sizeof(name));
    if (!rest || *rest || !*address || *address == '-' || *name == '-') {
        fdprintf(2, "usage: fetch URL [FILE]   (without FILE it prints it)\n");
        return 1;
    }
    file = *name ? name : 0;
    data = sbrk(0);
    set_url(address, 0);

    int rc = net_start();
    if (rc < 0)
        fail("", net_error(rc));
    unsigned length;
    for (int i = 0; ask(), read_head(&length); i++) {
        close(sock);
        if (i == REDIRECTS)
            fail(url.host, "it only sends us from one place to the next");
    }

    began = ticks();
    if (length == 0u - 2) {
        copy_chunks();
    } else {
        if (length != 0u - 1)
            total = length;
        if (file && total > LIMIT)
            too_big();
        copy(length);
    }
    close(sock);
    end_progress();
    if (!file)
        return close(1) < 0;    /* the kernel has said why */

    /* Only now, so that a download that fails leaves the old file. */
    int out = open(file, O_WRONLY);
    if (out < 0)
        return 1;
    int written = write(out, data, (int)size);
    if (close(out) < 0 || written != (int)size) {
        fdprintf(2, "fetch: cannot save %s\n", file);
        return 1;
    }
    printf("%u bytes saved\n", size);
    return 0;
}
