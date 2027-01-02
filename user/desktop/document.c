#include "desktop.h"
#include "document.h"
#include "find.h"

#define SPARE 16384             /* bytes that a long text has room for before it
                                 * needs more memory */

/* ---- the bytes ---------------------------------------------------------- */

static void move_gap(struct document *d, int pos)
{
    int width = d->room - d->size;
    if (pos < d->gap)
        memmove(d->bytes + pos + width, d->bytes + pos,
                (size_t)(d->gap - pos));
    else
        memmove(d->bytes + d->gap, d->bytes + d->gap + width,
                (size_t)(pos - d->gap));
    d->gap = pos;
}

char *doc_bytes(struct document *d, int pos, int n)
{
    if (d->gap > pos && d->gap < pos + n)
        move_gap(d, pos);
    return d->bytes + pos + (pos < d->gap ? 0 : d->room - d->size);
}

int doc_reserve(struct document *d, int n)
{
    int need = d->size + n, tail = d->size - d->gap;
    /* Some to spare, or every key would have to move all of it. */
    int room = max(need, min(need + min(need / 8, SPARE) + 1024, DOC_MOST));
    if (need <= d->room)
        return 1;
    char *bytes = realloc(d->bytes, (size_t)room);
    if (!bytes)
        bytes = realloc(d->bytes, (size_t)(room = need));
    if (!bytes)
        return 0;
    memmove(bytes + room - tail, bytes + d->room - tail, (size_t)tail);
    d->bytes = bytes;
    d->room = room;
    return 1;
}

/* The character at s, where there are n bytes, and how many it takes. */
static unsigned get(const char *s, int n, int *length)
{
    uint32_t c = (unsigned char)*s;
    *length = c < 0x80 ? 1 : utf8_get(s, (uint32_t)n, &c);
    if (*length == 0) {
        *length = 1;
        c = 0xFFFD;                     /* no font has it, as in text.c */
    }
    return c;
}

int doc_next(struct document *d, int pos)
{
    int length, n = min(d->size - pos, 4);
    const char *s = doc_bytes(d, pos, n);
    if (n == 0)
        return pos;
    if (n > 1 && s[0] == '\r' && s[1] == '\n')
        return pos + 2;
    get(s, n, &length);
    return pos + length;
}

/* Where the character begins that the byte at a place belongs to. */
static int char_start(struct document *d, int pos)
{
    int first = max(pos - 3, 0), end = min(pos + 4, d->size), length;
    const char *s = doc_bytes(d, first, end - first) - first;
    if (pos >= d->size)
        return pos;
    if (pos > 0 && s[pos] == '\n' && s[pos - 1] == '\r')
        return pos - 1;
    for (int p = pos; p >= first; p--) {
        if ((s[p] & 0xC0) != 0x80) {
            get(s + p, end - p, &length);
            return p + length > pos ? p : pos;
        }
    }
    return pos;
}

int doc_previous(struct document *d, int pos)
{
    return pos == 0 ? 0 : char_start(d, pos - 1);
}

int doc_word_after(struct document *d, int pos)
{
    int length, n = min(d->size - pos, 4);
    if (n == 0)
        return 0;
    unsigned c = get(doc_bytes(d, pos, n), n, &length);
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == '_' ||
           (c >= 'a' && c <= 'z') || (c >= 0xC0 && c < 0x2000);
}

int doc_word_before(struct document *d, int pos)
{
    return pos > 0 && doc_word_after(d, doc_previous(d, pos));
}

int doc_find(struct document *d, const char *word, int *from, int *to)
{
    struct finder f;
    const char *s = doc_bytes(d, 0, d->size);
    int at = *from, length;
    find_begin(&f, word, 0);
    while (at < d->size) {
        unsigned c = get(s + at, d->size - at, &length);
        if (find_letter(&f, c, at)) {
            *from = f.from;
            *to = at + length;
            return 1;
        }
        at += length;
    }
    return 0;
}

/* ---- the rows ----------------------------------------------------------- */

/*
 * An edit moves everything behind it, but only the rows close to it are
 * broken in another way. So those in front of the gap in d->rows are kept as
 * the bytes before them, and those behind it as the bytes from there to the
 * end of the text: both stay right when something changes between them.
 */

#define ROW_MOST 1024           /* bytes in a row: only blanks, which take no
                                 * room at its end, can be that many */

/* So many dots are from one tab stop to the next. */
static int tab_of(const struct document *d)
{
    return d->font == TERMINAL ? 4 * TERMINAL_WIDTH : 32;
}

static int is_blank(unsigned c)
{
    return c == ' ' || c == '\t';
}

int doc_row_start(const struct document *d, int row)
{
    if (row >= d->count)
        return d->size;
    return row < d->front ? d->rows[row]
                          : d->size - d->rows[row + d->rows_room - d->count];
}

int doc_row_of(const struct document *d, int pos)
{
    int low = 0, high = d->count;
    while (high - low > 1) {
        int middle = (low + high) / 2;
        if (doc_row_start(d, middle) <= pos)
            low = middle;
        else
            high = middle;
    }
    return low;
}

int doc_caret_row(const struct document *d)
{
    return doc_row_of(d, d->to) - d->at_end;
}

/* The end of a row, without the line end if it has one. */
static int without_line_end(struct document *d, int start, int end)
{
    int n = min(end - start, 2);
    const char *s = doc_bytes(d, end - n, n);
    if (n == 0 || s[n - 1] != '\n')
        return end;
    return end - (n == 2 && s[0] == '\r' ? 2 : 1);
}

int doc_row_end(struct document *d, int row)
{
    return without_line_end(d, doc_row_start(d, row),
                            doc_row_start(d, row + 1));
}

int doc_advance(const struct document *d, int x, unsigned c)
{
    int tab = tab_of(d);
    return c == '\t' ? (x / tab + 1) * tab : x + char_width(d->font, c);
}

/* Where the row after this one begins, or -1 if the text ends first. A word
 * that is wider than a row begins in a new one and is broken anywhere. */
static int next_row(struct document *d, int start)
{
    int n = min(d->size - start, ROW_MOST), i = 0, x = 0, word = 0, length;
    const char *s = doc_bytes(d, start, n);
    while (i < n) {
        unsigned c = get(s + i, n - i, &length);
        if (c == '\n')
            return start + i + 1;
        if (c == '\r' && i + 1 < n && s[i + 1] == '\n')
            return start + i + 2;
        x = doc_advance(d, x, c);
        /* The last dot of a character is free. */
        if (!is_blank(c) && x > d->width + 1)
            return start + (word ? word : max(i, length));
        i += length;
        if (is_blank(c))
            word = i;
    }
    return start + n < d->size ? start + n : -1;
}

int doc_row_on_paper(struct document *d, int start, int width, int *next)
{
    int here = d->width;
    d->width = width;
    *next = next_row(d, start);
    d->width = here;
    return without_line_end(d, start, *next < 0 ? d->size : *next);
}

/* Make room for n more rows. */
static int reserve_rows(struct document *d, int n)
{
    int need = d->count + n, room = need + need / 2 + 64;
    int behind = d->count - d->front;
    if (need <= d->rows_room)
        return 1;
    int *rows = realloc(d->rows, (size_t)room * sizeof(*rows));
    if (!rows)
        rows = realloc(d->rows, (size_t)(room = need) * sizeof(*rows));
    if (!rows)
        return 0;
    memmove(rows + room - behind, rows + d->rows_room - behind,
            (size_t)behind * sizeof(*rows));
    d->rows = rows;
    d->rows_room = room;
    return 1;
}

static void move_front(struct document *d, int front)
{
    int away = d->rows_room - d->count;
    for (; d->front < front; d->front++)
        d->rows[d->front] = d->size - d->rows[d->front + away];
    while (d->front > front) {
        d->front--;
        d->rows[d->front + away] = d->size - d->rows[d->front];
    }
}

/* Break the text again from the last row in front of the gap on, until a row
 * begins where one did before: then nothing else changes. */
static int wrap(struct document *d)
{
    for (;;) {
        int next = next_row(d, d->rows[d->front - 1]);
        while (d->count > d->front &&
               (next < 0 || doc_row_start(d, d->front) < next))
            d->count--;
        if (next < 0 ||
            (d->count > d->front && doc_row_start(d, d->front) == next))
            return 1;
        if (!reserve_rows(d, 1))
            return 0;
        d->rows[d->front++] = next;
        d->count++;
    }
}

int doc_wrap(struct document *d, int width)
{
    d->width = width;
    d->count = d->front = 0;
    if (!reserve_rows(d, 1))
        return 0;
    d->rows[0] = 0;
    d->count = d->front = 1;
    return wrap(d);
}

int doc_x(struct document *d, int row, int pos)
{
    int start = doc_row_start(d, row), n = pos - start, x = 0, length;
    const char *s = doc_bytes(d, start, n);
    for (int i = 0; i < n; i += length)
        x = doc_advance(d, x, get(s + i, n - i, &length));
    return x;
}

int doc_place(struct document *d, int row, int x, int *at_end)
{
    *at_end = 0;
    if (row < 0)
        return 0;
    if (row >= d->count)
        return d->size;
    int start = doc_row_start(d, row), end = doc_row_end(d, row);
    int n = end - start, i = 0, left = 0, length;
    const char *s = doc_bytes(d, start, n);
    while (i < n) {
        int right = doc_advance(d, left, get(s + i, n - i, &length));
        if (x < left + (right - left) / 2 + 1)
            break;
        left = right;
        i += length;
    }
    /* What is typed at the end of a row belongs to its last word, and not in
     * front of the next one. */
    if (i == n && n > 0 && row + 1 < d->count &&
        end == doc_row_start(d, row + 1)) {
        if (is_blank((unsigned char)s[n - 1]))
            i--;
        else
            *at_end = 1;
    }
    return start + i;
}

/* ---- the history -------------------------------------------------------- */

/* So many bytes at a place, the new ones, took the place of others. Those
 * that are not in the text now are here. Going back turns a step round. */
struct step {
    struct step *older;         /* or for redo the one after it */
    int kind, id;
    int pos, in, out;
    int from, to;               /* what was selected before */
    char bytes[];               /* those that are out */
};

#define STEPS_MAX 1000
#define KEPT_MAX  DOC_MOST      /* bytes in them, but for the last one */

static void free_steps(struct step **list)
{
    while (*list) {
        struct step *s = *list;
        *list = s->older;
        free(s);
    }
}

/* What the text is now has a number: that of the step that led to it. */
static int state(const struct document *d)
{
    return d->undo ? d->undo->id : d->bottom;
}

int doc_changed(const struct document *d)
{
    return state(d) != d->saved;
}

void doc_saved(struct document *d)
{
    d->saved = state(d);
    d->run = ONCE;
}

static void forget_all(struct document *d)
{
    d->bottom = state(d);
    free_steps(&d->undo);
    free_steps(&d->redo);
    d->run = ONCE;
}

static void forget_oldest(struct document *d)
{
    int kept = 0, count = 1;
    for (struct step *s = d->undo; s->older; s = s->older) {
        kept += s->older->out;
        if (++count > STEPS_MAX || kept > KEPT_MAX) {
            d->bottom = s->older->id;
            free_steps(&s->older);
            return;
        }
    }
}

/* A step with room for so many bytes. */
static struct step *new_step(int out)
{
    return malloc(sizeof(struct step) + (size_t)out);
}

/* Does one more key belong to the last step? */
static int continues(struct document *d, int kind, int pos, int out,
                     const char *text)
{
    const struct step *s = d->undo;
    if (kind == ONCE || kind != d->run || !s || d->redo || !doc_changed(d))
        return 0;
    if (kind == TYPED)          /* until another word begins */
        return out == 0 && pos == s->pos + s->in &&
               ((unsigned char)*text <= ' ' ||
                (unsigned char)*doc_bytes(d, pos - 1, 1) > ' ');
    return pos + (kind == BACKSPACED ? out : 0) == s->pos;
}

/* Remember an edit that comes next. 0 if there isn't enough memory. */
static int record(struct document *d, int kind, int pos, int out,
                  const char *text, int in)
{
    struct step *s = d->undo, *new;
    if (continues(d, kind, pos, out, text)) {
        new = realloc(s, sizeof(*s) + (size_t)(s->out + out));
        if (!new)
            return 0;
        d->undo = new;
        if (kind == BACKSPACED) {
            memmove(new->bytes + out, new->bytes, (size_t)new->out);
            new->pos = pos;
        }
        memcpy(new->bytes + (kind == BACKSPACED ? 0 : new->out),
               doc_bytes(d, pos, out), (size_t)out);
        new->out += out;
        new->in += in;
        return 1;
    }
    free_steps(&d->redo);
    new = new_step(out);
    if (!new)
        return 0;
    *new = (struct step){ s, kind, ++d->last_id, pos, in, out, d->from,
                          d->to };
    memcpy(new->bytes, doc_bytes(d, pos, out), (size_t)out);
    d->undo = new;
    forget_oldest(d);
    return 1;
}

/* ---- editing ------------------------------------------------------------ */

/* More rows than these bytes can add. Two rows that follow each other have
 * more in them than fits into one, and whatever is moved on by an edit takes
 * one more at most. */
static int rows_for(const struct document *d, const char *s, int n)
{
    int lines = 0, x = 0, length;
    for (int i = 0; i < n; i += length) {
        unsigned c = get(s + i, n - i, &length);
        lines += c == '\n';
        x += c == '\t' ? tab_of(d) : char_width(d->font, c);
    }
    return lines + 2 * (x / d->width) + 8;
}

/* There is room for it already. */
static void change(struct document *d, int pos, int out, const char *text,
                   int in)
{
    int count = d->count, row = doc_row_of(d, pos);
    /* If the word at the beginning of the row gets shorter, it may fit into
     * the row above. If that word began in the row above, it is about the one
     * above that. */
    int start = max(row - 2, 0), last = doc_row_of(d, pos + out);
    int here = doc_row_start(d, row);
    int above = doc_row_start(d, max(row - 1, 0));

    move_front(d, start + 1);
    d->count -= last - start;
    move_gap(d, pos);
    d->size -= out;
    memcpy(d->bytes + pos, text, (size_t)in);
    d->gap += in;
    d->size += in;
    wrap(d);

    d->first = row;
    d->last = d->front - 1;
    if (d->count == count && doc_row_start(d, max(row - 1, 0)) != above)
        d->first = row - 2;
    else if (d->count == count && doc_row_start(d, row) != here)
        d->first = row - 1;
}

/* When bytes meet they can become one character, with the caret in it. */
static void select(struct document *d, int from, int to)
{
    d->from = char_start(d, from);
    d->to = char_start(d, to);
    d->at_end = 0;
}

int doc_replace(struct document *d, int kind, int from, int to,
                const char *text, int n)
{
    int out = to - from;
    if (n == 0 && out == 0)
        return 1;
    while (!doc_reserve(d, n - out) ||
           !reserve_rows(d, rows_for(d, text, n)) ||
           (kind != FOR_GOOD && !record(d, kind, from, out, text, n))) {
        if (!d->undo && !d->redo)
            return 0;
        forget_all(d);          /* the text matters more */
    }
    if (kind == FOR_GOOD) {
        forget_all(d);
        d->bottom = ++d->last_id;
    }
    change(d, from, out, text, n);
    select(d, from + n, from + n);
    d->run = kind;
    return 1;
}

/* Undo the first step of one list, and put it into the other. The text has
 * been there before, so there is room for its bytes. */
static struct step *turn(struct document *d, struct step **list,
                         struct step **other)
{
    struct step *s = *list, *new = new_step(s->in);
    if (!new || !reserve_rows(d, rows_for(d, s->bytes, s->out))) {
        free(new);
        return 0;
    }
    *new = *s;
    new->in = s->out;
    new->out = s->in;
    memcpy(new->bytes, doc_bytes(d, s->pos, s->in), (size_t)s->in);
    change(d, s->pos, s->in, s->bytes, s->out);
    *list = s->older;
    new->older = *other;
    *other = new;
    free(s);
    d->run = ONCE;
    return new;
}

int doc_undo(struct document *d)
{
    const struct step *s = turn(d, &d->undo, &d->redo);
    if (s)
        select(d, s->from, s->to);
    return s != 0;
}

int doc_redo(struct document *d)
{
    const struct step *s = turn(d, &d->redo, &d->undo);
    if (s)
        select(d, s->pos + s->in, s->pos + s->in);
    return s != 0;
}

void doc_free(struct document *d)
{
    forget_all(d);
    free(d->bytes);
    free(d->rows);
}
