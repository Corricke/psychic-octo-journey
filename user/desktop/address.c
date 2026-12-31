#include "address.h"

/* Addresses of pages, on the disk and in the network. */

int starts(const char *s, const char *with)
{
    while (*with && lower(*s) == *with) {
        s++;
        with++;
    }
    return !*with;
}

int length_until(const char *s, const char *marks)
{
    int n = 0;
    while (s[n] && !strchr(marks, s[n]))
        n++;
    return n;
}

int same_page(const char *a, const char *b)
{
    int n = length_until(a, "#");
    return n == length_until(b, "#") && memcmp(a, b, (size_t)n) == 0;
}

/* What is in front of the colon in "mailto:me": how long that is, or 0. */
static int scheme(const char *link)
{
    int n = 0;
    while ((lower(link[n]) >= 'a' && lower(link[n]) <= 'z') ||
           (n && link[n] && strchr("0123456789+-.", link[n])))
        n++;
    return link[n] == ':' ? n : 0;
}

/* Take "." and ".." out of the first n bytes. Returns how many are left. */
static int tidy_path(char *path, int n)
{
    int to = 0;
    for (int i = 0, end; i < n; i = end) {
        for (end = i + 1; end < n && path[end] != '/'; )
            end++;
        int length = end - i;           /* of "/name" */
        int up = length == 3 && path[i + 1] == '.' && path[i + 2] == '.';
        if (up || (length == 2 && path[i + 1] == '.')) {
            while (up && to > 0 && path[--to] != '/')
                ;
            if (end == n)               /* what is left is a folder */
                path[to++] = '/';
        } else {
            memmove(path + to, path + i, (size_t)length);
            to += length;
        }
    }
    if (!to)
        path[to++] = '/';
    return to;
}

/* A link in a file to another one. */
static int join_paths(char to[LINK_SIZE], const char *base, const char *link)
{
    int n = 0, size = (int)strlen(link);
    if (link[0] != '/') {
        n = length_until(base, "?#");
        while (n > 0 && base[n - 1] != '/' && link[0] != '?')
            n--;
    }
    if (n + size >= LINK_SIZE)
        return 0;
    memcpy(to, base, (size_t)n);
    memcpy(to + n, link, (size_t)size + 1);
    int end = length_until(to, "?#"), left = tidy_path(to, end);
    memmove(to + left, to + end, strlen(to + end) + 1);
    return 1;
}

/* One to another computer, or in a page from there. */
static int join_urls(char to[LINK_SIZE], const char *base, const char *link)
{
    const char *why = url_join(to, base, link);
    const char *name = link + length_until(link, "#");
    int n = (int)strlen(to), whole = starts(link, "http");
    if (why && !*to) {
        /* It is asked for as it is, to hear what is wrong. */
        if (!whole && !(link[0] == '/' && link[1] == '/'))
            return 0;
        snprintf(to, LINK_SIZE, "%s%s", whole ? "" : "http:", link);
        return strlen(link) + 6 < LINK_SIZE;
    }
    if (n + 1 + (int)strlen(name) >= LINK_SIZE)
        return 0;
    if (why) {                          /* "http" is what could be tried */
        memmove(to + 5, to + 4, (size_t)n++ - 3);
        to[4] = 's';
    }
    memcpy(to + n, name, strlen(name) + 1);
    return 1;
}

int join_address(char to[LINK_SIZE], const char *base, const char *link)
{
    if (link[0] == '#') {
        int n = length_until(base, "#");
        if (n + strlen(link) >= LINK_SIZE)
            return 0;
        memcpy(to, base, (size_t)n);
        memcpy(to + n, link, strlen(link) + 1);
        return 1;
    }
    if (starts(link, "http:") || starts(link, "https:") ||
        (link[0] == '/' && link[1] == '/'))
        return join_urls(to, base, link);
    if (scheme(link))
        return 0;
    return base[0] == '/' ? join_paths(to, base, link)
                          : join_urls(to, base, link);
}

int typed_address(char to[LINK_SIZE], char *text)
{
    static char whole[LINK_SIZE + 8];
    const char *s = trim(text);
    int n = scheme(s);
    /* In "example.com:80" that isn't one. */
    int has_one = s[0] == '/' || (n && !(s[n + 1] >= '0' && s[n + 1] <= '9'));
    snprintf(whole, sizeof(whole), "%s%s", has_one ? "" : "http://", s);
    return *s && join_address(to, "/", whole);
}

/* ---- files -------------------------------------------------------------- */

static int hex_digit(char c)
{
    c = lower(c);
    return c >= '0' && c <= '9' ? c - '0' :
           c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The first character, which can be written as "%20". */
static char take_char(const char **s)
{
    const char *at = (*s)++;
    if (*at != '%' || hex_digit(at[1]) < 0 || hex_digit(at[2]) < 0)
        return *at;
    *s += 2;
    return (char)(hex_digit(at[1]) * 16 + hex_digit(at[2]));
}

int path_of(char path[PATH_SIZE], const char *address)
{
    int n = 0;
    path[0] = '\0';
    while (*address && *address != '#' && *address != '?') {
        char c = take_char(&address);
        if (!c || n == PATH_SIZE - 1)
            return 0;
        path[n++] = c;
        path[n] = '\0';
    }
    return 1;
}

void address_of(char address[LINK_SIZE], const char *path)
{
    int n = 0;
    for (; *path && n < LINK_SIZE - 4; path++) {
        if (strchr("%#?", *path)) {
            snprintf(address + n, 4, "%%%x", (unsigned)*path);
            n += 3;
        } else {
            address[n++] = *path;
        }
    }
    address[n] = '\0';
}

void name_in(char name[NAME_SIZE], const char *address)
{
    const char *from = address, *end = address + length_until(address, "?#");
    int n = 0;
    uint32_t c;
    while (end > address && end[-1] == '/')
        end--;
    for (const char *s = address; s < end; s++)
        if (*s == '/')
            from = s + 1;
    /* Without a path it is the computer's name, and perhaps a port. */
    int host = address[0] != '/' && from - address <= 8;
    while (from < end && n < NAME_SIZE - 1 && !(host && *from == ':'))
        name[n++] = take_char(&from);
    name[n] = '\0';
    for (int i = 0, length; i < n; i += length) {
        length = utf8_get(name + i, (unsigned)(n - i), &c);
        if (!length || c < ' ' || c == 0x7F ||
            (length == 1 && strchr("\"*/:<>?\\|", name[i]))) {
            name[i] = '_';
            length = 1;
        }
    }
    while (n && (name[n - 1] == '.' || name[n - 1] == ' '))
        name[--n] = '\0';
    if (!n)
        snprintf(name, NAME_SIZE, "page");
}

/* ---- the start page ----------------------------------------------------- */

const char *next_escaped(const char **text, int *n)
{
    const char *s = *text, *part = s;
    *n = length_until(s, "<&\"");
    if (!*s)
        return 0;
    if (!*n) {
        part = *s == '<' ? "&lt;" : *s == '&' ? "&amp;" : "&quot;";
        *n = (int)strlen(part);
        s++;
    } else {
        s += *n;
    }
    *text = s;
    return part;
}
