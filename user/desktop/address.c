#include "address.h"

/* Addresses of pages, on the disk and in the network. */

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
    url_tidy(to);
    return 1;
}

/* One to another computer, or in a page from there. */
static int join_urls(char to[LINK_SIZE], const char *base, const char *link)
{
    const char *why = url_join(to, base, link);
    const char *name = link + length_until(link, "#");
    int n = (int)strlen(to), whole = starts(link, "http") != 0;
    if (why) {
        /* It is asked for as it is, to hear what is wrong. */
        if (!whole && !(link[0] == '/' && link[1] == '/'))
            return 0;
        snprintf(to, LINK_SIZE, "%s%s", whole ? "" : "http:", link);
        return strlen(link) + 6 < LINK_SIZE;
    }
    if (n + 1 + (int)strlen(name) >= LINK_SIZE)
        return 0;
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
    if (url_scheme(link))
        return 0;
    return base[0] == '/' ? join_paths(to, base, link)
                          : join_urls(to, base, link);
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* What follows "http://", also where that is only meant: in "http//example.com"
 * and "http:/example.com". Or null. */
static const char *behind(const char *s, const char *http)
{
    s = starts(s, http);
    if (!s || !(starts(s, "//") || (*s == ':' && !is_digit(s[1]))))
        return 0;
    for (s += *s == ':'; *s == '/'; )
        s++;
    return s;
}

int typed_address(char to[LINK_SIZE], char *text)
{
    static char whole[LINK_SIZE + 8];
    const char *s = trim(text), *site = behind(s, "http");
    const char *safe = behind(s, "https");
    int n = url_scheme(s);
    /* But "localhost:80" has none. */
    int other = s[0] == '/' || (n && !is_digit(s[n + 1]));
    if (site || safe)
        snprintf(whole, sizeof(whole), "http%s://%s", safe ? "s" : "",
                 safe ? safe : site);
    else
        snprintf(whole, sizeof(whole), "%s%s", other ? "" : "http://", s);
    if (*s && !join_address(to, "/", whole))
        snprintf(to, LINK_SIZE, "%s", s);
    return *s != '\0';
}

/* ---- files -------------------------------------------------------------- */

/* The first character, which can be written as "%20". */
static char take_char(const char **s)
{
    const char *at = (*s)++;
    if (*at != '%' || hex_digit(at[1]) < 0 || hex_digit(at[2]) < 0)
        return *at;
    *s += 2;
    return (char)(hex_digit(at[1]) * 16 + hex_digit(at[2]));
}

void decode(char to[LINK_SIZE], const char *coded)
{
    while ((*to++ = take_char(&coded)))
        ;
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

/* What a name can have in OctoOS. */
static int is_plain(uint32_t c)
{
    return utf8_plain(c) && (c > 0x7F || !strchr("\"*/:<>?\\|", (int)c));
}

/* Make a name of n bytes. */
static void make_name(char name[NAME_SIZE], char *all, int size)
{
    int n = 0, length;
    /* Other systems can write an accent as a character of its own. */
    for (int i = 0; i < size; i += length) {
        uint32_t c = 0;
        length = max(utf8_get(all + i, (unsigned)(size - i), &c), 1);
        if (is_plain(c))
            n += utf8_put(c, all + n);
        else if (c < 0x300 || c >= 0x370)
            all[n++] = '_';
    }
    while (n && (all[n - 1] == '.' || all[n - 1] == ' '))
        n--;
    all[n] = '\0';

    /* What is too long keeps its ending. */
    const char *ending = ending_of(all);
    length = min((int)(ending - all), NAME_SIZE - 1 - (int)strlen(ending));
    while (length > 0 && (all[length] & 0xC0) == 0x80)
        length--;
    memcpy(name, all, (size_t)length);
    snprintf(name + length, (size_t)(NAME_SIZE - length), "%s",
             n ? ending : "page");
}

void name_for(char name[NAME_SIZE], const char *title)
{
    char all[NAME_SIZE];
    snprintf(all, sizeof(all), "%s", title);
    make_name(name, all, (int)strlen(all));
}

void name_in(char name[NAME_SIZE], const char *address)
{
    static char all[LINK_SIZE];
    const char *from = address, *end = address + length_until(address, "?#");
    int size = 0;
    while (end > address && end[-1] == '/')
        end--;
    for (const char *s = address; s < end; s++)
        if (*s == '/')
            from = s + 1;
    /* Without a path it is the computer's name, and perhaps a port. */
    int host = address[0] != '/' && from - address <= 8;
    while (from < end && !(host && *from == ':'))
        all[size++] = take_char(&from);
    make_name(name, all, size);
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
