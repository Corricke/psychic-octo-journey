#include "address.h"
#include "desktop.h"
#include "page.h"

/*
 * The pages from the network that Web has shown, in a text file with a line for
 * each, the newest at the end:
 *
 *     2026-12-29 14:05 http://example.com/ Example Domain
 *
 * A visit only adds to its end. Everybody can change the file, so lines that
 * make no sense don't count.
 */

#define MOST 65536              /* bytes. Before it gets larger than that, the
                                 * older half goes */

/* ---- writing ------------------------------------------------------------ */

/* After this nobody is told if something has gone wrong. */
void remember_page(const char *title, const char *address)
{
    static unsigned left;       /* it was so large when this was done last */
    const struct machine *m = &machine;
    struct dir_entry e;
    unsigned size = look_up(HISTORY, &e) ? e.size : 0;
    int room = 40 + (int)strlen(address) + (int)strlen(title);
    int old_size = 0, from = 0, fd;
    char *old = 0, *line = malloc((size_t)room);
    if (!line)
        return;
    /* Where it was in the page doesn't matter. */
    snprintf(line, (size_t)room, "\n%d-%d%d-%d%d %d%d:%d%d %s", m->year,
             m->month / 10, m->month % 10, m->day / 10, m->day % 10,
             m->hour / 10, m->hour % 10, m->minute / 10, m->minute % 10,
             address);
    int n = length_until(line, "#");
    snprintf(line + n, (size_t)(room - n), " %s\n", title);

    /* If somebody else has changed the file, its last line may have no end. */
    int is_full = size + strlen(line) > MOST;
    if (size && (size != left || is_full))
        old = read_all(HISTORY, &old_size);
    const char *new = line + !(old_size && old[old_size - 1] != '\n');
    if (is_full) {
        from = max(old_size - MOST / 2, 0);
        while (from < old_size && old[from - 1] != '\n')
            from++;
    }
    forget();
    fd = is_full && !old ? -1 : open(HISTORY, is_full ? O_WRONLY : O_APPEND);
    if (fd >= 0) {
        if (is_full)
            write(fd, old + from, old_size - from);
        write(fd, new, (int)strlen(new));
        left = (is_full ? (unsigned)(old_size - from) : size) + strlen(new);
        if (close(fd) < 0)
            left = 0;
    }
    free(old);
    free(line);
    forget();
}

void forget_pages(void)
{
    struct dir_entry e;
    forget();
    if (look_up(HISTORY, &e) && remove_any(HISTORY) < 0)
        complain("The list can't be deleted.");
}

/* ---- the page about it -------------------------------------------------- */

/* So many days after the same one, for all dates from 1900 on. */
static int day_number(int year, int month, int day)
{
    year -= month <= 2;
    month += month <= 2 ? 9 : -3;       /* a year that begins with March */
    return 365 * year + year / 4 - year / 100 + year / 400 +
           (153 * month + 2) / 5 + day;
}

/* What a line says; its address and title have a NUL behind them. 0 if it makes
 * no sense. */
struct entry {
    int year, month, day;
    char *address, *title;
};
static int read_entry(char *s, struct entry *e)
{
    static const char marks[] = "-- : ";
    int numbers[5];
    for (int i = 0; i < 5; i++) {
        int n = 0;
        for (; is_digit(*s) && n < 10000; s++)
            n = 10 * n + *s - '0';
        if (*s++ != marks[i])
            return 0;
        numbers[i] = n;
    }
    e->year = numbers[0];
    e->month = numbers[1];
    e->day = numbers[2];
    e->address = s;
    s += length_until(s, " \r");
    e->title = *s ? s + 1 : e->address;
    *s = '\0';
    s = e->title;
    s[length_until(s, "\r")] = '\0';
    return e->month >= 1 && e->month <= 12 && e->day >= 1 && e->day <= 31 &&
           (starts(e->address, "http://") || starts(e->address, "https://"));
}

static void add(struct page *p, const char *s)
{
    html_add(p, s, (int)strlen(s));
}

static void add_escaped(struct page *p, const char *s)
{
    const char *part;
    int n;
    while ((part = next_escaped(&s, &n)))
        html_add(p, part, n);
}

static void add_day(struct page *p, const struct entry *e)
{
    int ago = day_number(machine.year, machine.month, machine.day) -
              day_number(e->year, e->month, e->day);
    char text[60];
    if (ago == 0 || ago == 1)
        snprintf(text, sizeof(text), "%s", ago ? "Yesterday" : "Today");
    else
        snprintf(text, sizeof(text), "%d %s %d", e->day,
                 month_names[e->month - 1], e->year);
    add(p, "</ul><h2>");
    add(p, text);
    add(p, "</h2><ul>");
}

static void add_link(struct page *p, const struct entry *e)
{
    char *site = e->address + 7 + (e->address[4] != ':');
    add(p, "<li><a href=\"");
    add_escaped(p, e->address);
    add(p, "\">");
    add_escaped(p, *e->title ? e->title : e->address);
    add(p, "</a> ");
    html_add(p, site, length_until(site, "/?:"));
}

/* From the end of the file to its beginning. What was seen several times on one
 * day is there once. Returns 0 if there is nothing. */
static int add_entries(struct page *p, char *s, int size)
{
    struct seen {
        unsigned sum;           /* of its letters */
        const char *address;
    } *seen;
    int start = max(size - MOST, 0), lines = 1, count = 0, any = 0;
    struct entry last = { 0 }, e;
    for (int i = start; i < size; i++)
        lines += s[i] == '\n';
    if (!(seen = malloc((size_t)lines * sizeof(*seen)))) {
        add(p, "There isn't enough memory for this list.");
        return 1;
    }
    for (int end = size, at; end > start; end = at - 1) {
        unsigned sum = 0;
        int i = 0;
        s[end] = '\0';
        for (at = end; at > start && s[at - 1] != '\n'; )
            at--;
        if (!read_entry(s + at, &e))
            continue;
        if (!any || e.day != last.day || e.month != last.month ||
            e.year != last.year) {
            add_day(p, &e);
            count = 0;
        }
        last = e;
        any = 1;
        for (const char *c = e.address; *c; c++)
            sum = 31 * sum + (unsigned char)*c;
        while (i < count && (seen[i].sum != sum ||
                             strcmp(seen[i].address, e.address) != 0))
            i++;
        if (i == count) {
            seen[count++] = (struct seen){ sum, e.address };
            add_link(p, &e);
        }
    }
    free(seen);
    return any;
}

struct page *history_page(void)
{
    struct page *p = html_new(SOURCE_HTML);
    struct dir_entry e;
    int there = look_up(HISTORY, &e), size;
    char *s = p && there ? read_all(HISTORY, &size) : 0;
    if (!p)
        return 0;
    add(p, "<title>History</title><h1>History</h1><p>");
    if (there)
        add(p, "<form><button>Clear History</button></form>");
    if (there && !s)
        add(p, why());
    else if (!there || !add_entries(p, s, size))
        add(p, "There is no page from the network in this list yet.");
    html_end(p, 0);
    free(s);
    return p;
}
