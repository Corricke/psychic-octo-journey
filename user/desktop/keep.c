#include "address.h"
#include "desktop.h"

/* Keep This Page: a link to it in the start page, which is a file that anybody
 * can change. The links go to the end of the list that is marked for them. If
 * there is none, a new one begins at the end of the page. "make disk" looks for
 * lines as they are written here, to put them into a newer start page. */

#define MARK   "id=\"kept\""
#define FOLDER "/web"
#define MOST   (1024 * 1024)

/* Where `text`, which has no capital letters, is in s, from `from` on. -1 if it
 * isn't there. */
static int find(const char *s, int from, const char *text)
{
    for (; s[from]; from++)
        if (starts(s + from, text))
            return from;
    return -1;
}

/* Does what is in quotes there mean this address? */
static int means(const char *s, const char *address)
{
    for (; *address && *s == *address; address++)
        s += starts(s, "&amp;") ? 5 : 1;
    return !*address && *s == '"';
}

static int is_kept(const char *s, const char *address)
{
    static const char link[] = "href=\"";
    for (int i = 0; (i = find(s, i, link)) >= 0; i++)
        if (means(s + i + sizeof(link) - 1, address))
            return 1;
    return 0;
}

/* The whole start page, or a new one if there is none, with *size bytes and a
 * NUL. Null if that can't be, and has been said. */
static char *read_start(int *size)
{
    static const char new[] =
        "<title>Start</title>\n\n<h1>Start</h1>\n\n<ul " MARK ">\n</ul>\n";
    struct dir_entry e;
    int there = look_up(START, &e) && !e.is_dir, got = -1;
    unsigned n = there ? e.size : sizeof(new) - 1;
    if (n > MOST) {
        ask(CAUTION, "The start page is too long for another link.", "OK");
        return 0;
    }
    char *s = malloc(n + 1);
    if (!s) {
        ask(CAUTION, "There isn't enough memory for this.", "OK");
        return 0;
    }
    s[n] = '\0';
    *size = (int)n;
    if (!there) {
        memcpy(s, new, n);
        if (folder_exists(FOLDER) == 0)
            make_folder(FOLDER);
        return s;
    }
    forget();
    int fd = open(START, O_RDONLY);
    if (fd >= 0) {
        got = read(fd, s, *size);
        close(fd);
    }
    if (got == *size)
        return s;
    free(s);
    complain("The start page can't be read.");
    return 0;
}

static void write_text(int fd, const char *s)
{
    write(fd, s, (int)strlen(s));
}

static void write_escaped(int fd, const char *s)
{
    const char *part;
    int n;
    while ((part = next_escaped(&s, &n)))
        write(fd, part, n);
}

void keep_page(const char *title, const char *address)
{
    int size;
    char *page = read_start(&size), text[400];
    if (!page)
        return;
    if (is_kept(page, address)) {
        free(page);
        ask(NOTE, "This page is on the start page already.", "OK");
        return;
    }
    int mark = find(page, 0, MARK), at = -1;
    if (mark >= 0)
        at = find(page, mark, "</ul>");
    int is_new = at < 0;
    if (is_new)
        at = find(page, 0, "</body>");
    if (at < 0)
        at = size;

    /* If something goes wrong, the file stays as it was, and close says so. */
    forget();
    int fd = open(START, O_WRONLY);
    if (fd >= 0) {
        write(fd, page, at);
        if (is_new)
            write_text(fd, "\n<h2>Kept pages</h2>\n\n<ul " MARK ">\n");
        write_text(fd, "<li><a href=\"");
        write_escaped(fd, address);
        write_text(fd, "\">");
        write_escaped(fd, title);
        write_text(fd, "</a>\n");
        if (is_new)
            write_text(fd, "</ul>\n\n");
        write(fd, page + at, size - at);
    }
    free(page);
    if (fd < 0 || close(fd) < 0) {
        complain("The start page can't be changed.");
        return;
    }
    snprintf(text, sizeof(text), "“%s” is on the start page now.", title);
    ask(NOTE, text, "OK");
}
