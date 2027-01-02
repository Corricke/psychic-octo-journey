#include "draw.h"
#include "letter.h"
#include "sheet.h"

/* The files of a sheet, and a part of one as a text for the clipboard. */

/*
 * A .sheet is a text. Its first line has the number of its version, and each
 * other one says something about a column (B), a row (4) or a cell (B4), which
 * also has contents, just as somebody would type them:
 *
 *   OctoOS sheet 1
 *   A width 120
 *   B 1234.50
 *   1 bold
 *   A1: Rent
 *   B2: 850
 *   B3 plain: 12
 *   B14 1234.50 bold: =SUM(B2:B13)
 *
 * A cell looks as its column and its row say, unless it says itself how.
 */
static const char first_line[] = "OctoOS sheet ";
#define VERSION 1

static const char *const looks[] = { "", " 1234", " 1234.50", " 12%" };

/* ---- writing ------------------------------------------------------------ */

#define PIECE 4096

/* Into a file, or if there is none, into memory. */
struct output {
    int fd, failed;
    char *bytes;
    int n, room;
    char text[CONTENT_SIZE];    /* for what is written next */
};

static void flush(struct output *o)
{
    if (o->n > 0 && write(o->fd, o->bytes, o->n) != o->n)
        o->failed = 1;
    o->n = 0;
}

static void put(struct output *o, const char *s, int n)
{
    if (o->n + n > o->room && o->fd >= 0)
        flush(o);
    if (o->n + n > o->room) {
        int room = o->n + n + o->n / 2 + PIECE;
        char *bytes = o->failed ? 0 : realloc(o->bytes, (size_t)room);
        if (!bytes) {
            o->failed = 1;
            return;
        }
        o->bytes = bytes;
        o->room = room;
    }
    memcpy(o->bytes + o->n, s, (size_t)n);
    o->n += n;
}

static void put_text(struct output *o, const char *s)
{
    put(o, s, (int)strlen(s));
}

static void put_look(struct output *o, int look)
{
    put_text(o, look ? looks[look & NUMBER_LOOK] : " plain");
    put_text(o, look & IS_BOLD ? " bold" : "");
}

static void write_lines(const struct sheet *s, struct output *o)
{
    struct area all = { 0, 0, ROWS - 1, COLUMNS - 1 };
    const struct cell *c;
    char name[8], line[40];
    int row = 0, column = 0;
    snprintf(line, sizeof(line), "%s%d\n", first_line, VERSION);
    put_text(o, line);
    for (int i = 0; i < COLUMNS; i++) {
        if (!s->widths[i] && !s->looks[i])
            continue;
        column_name(name, i);
        snprintf(line, sizeof(line), s->widths[i] ? "%s width %d" : "%s",
                 name, s->widths[i]);
        put_text(o, line);
        if (s->looks[i])
            put_look(o, s->looks[i]);
        put_text(o, "\n");
    }
    for (int i = 0; i < s->count; i++) {
        if (!s->rows[i].look)
            continue;
        snprintf(line, sizeof(line), "%d", i + 1);
        put_text(o, line);
        put_look(o, s->rows[i].look);
        put_text(o, "\n");
    }
    for (; (c = sheet_next(s, &all, &row, &column)); column++) {
        cell_name(name, row, column);
        cell_content(c, o->text);
        put_text(o, name);
        if (c->look != sheet_usual(s, row, column))
            put_look(o, c->look);
        put_text(o, *o->text ? ": " : ":");
        put_text(o, o->text);
        put_text(o, "\n");
    }
}

/* What a cell shows, with all digits that matter: what was calculated has 15 of
 * them. */
static const char *value_of(const struct cell *c, char text[CONTENT_SIZE])
{
    struct cell value = *c;
    value.look = AS_TYPED;
    if (c->kind != NUMBER && c->kind != PERCENT)
        return cell_shown(&value, text, 15);
    cell_content(c, text);
    return text;
}

/* With another point. If that isn't the usual one, 1.125 could be taken for
 * more than a thousand later: 1.1250 can't. */
static void write_point(char *text, int comma, int is_usual)
{
    char *point = strchr(text, '.'), *end = text + strlen(text);
    if (!point)
        return;
    if (!is_usual && !point_of(text)) {
        end -= end[-1] == '%';
        memmove(end + 1, end, strlen(end) + 1);
        *end = '0';
    }
    *point = comma ? ',' : '.';
}

/* A cell of a table. What has one of these signs in it stands in quotes. */
static void write_value(const struct sheet *s, struct output *o,
                        const struct cell *c, const char *signs, int is_usual)
{
    const char *text = value_of(c, o->text);
    if (c->shows == NUMBER || c->shows == PERCENT)
        write_point(o->text, s->comma, is_usual);
    int n = (int)strlen(text), in_quotes = *text == ' ' ||
                                           (n && text[n - 1] == ' ');
    for (const char *p = text; *p; p++)
        in_quotes |= *p == '"' || strchr(signs, *p);
    if (!in_quotes) {
        put(o, text, n);
        return;
    }
    put(o, "\"", 1);
    for (; *text; text++)
        put(o, *text == '"' ? "\"\"" : text, 1 + (*text == '"'));
    put(o, "\"", 1);
}

static void write_table(const struct sheet *s, struct output *o)
{
    struct area used = sheet_used(s);
    char own[2] = { s->separator, '\0' };
    /* A semicolon is taken for the separator if there are as many as commas, and
     * either of them if there is no other. */
    const char *signs = s->separator == ',' || used.right == 0 ? ",;" : own;
    int is_usual = s->comma == (s->separator == ';' && used.right > 0);
    put_text(o, s->has_mark ? "\xEF\xBB\xBF" : "");
    for (int row = 0; row <= used.bottom; row++) {
        for (int i = 0; i <= used.right; i++) {
            const struct cell *c = sheet_cell(s, row, i);
            if (i)
                put(o, &s->separator, 1);
            if (c)
                write_value(s, o, c, signs, is_usual);
        }
        put_text(o, s->is_dos ? "\r\n" : "\n");
    }
}

/* Null if there isn't enough memory. */
static struct output *new_output(int fd)
{
    struct output *o = malloc(sizeof(*o));
    if (!o)
        return 0;
    *o = (struct output){ .fd = fd, .bytes = malloc(PIECE), .room = PIECE };
    if (!o->bytes) {
        free(o);
        return 0;
    }
    return o;
}

int sheet_write(const struct sheet *s, int fd, int is_csv)
{
    struct output *o = new_output(fd);
    if (!o)
        return 0;
    if (is_csv)
        write_table(s, o);
    else
        write_lines(s, o);
    flush(o);
    int ok = !o->failed;
    free(o->bytes);
    free(o);
    return ok;
}

int sheet_is_more(const struct sheet *s)
{
    struct area all = { 0, 0, ROWS - 1, COLUMNS - 1 };
    int row = 0, column = 0;
    const struct cell *c;
    for (int i = 0; i < COLUMNS; i++)
        if (s->looks[i])
            return 1;
    for (; (c = sheet_next(s, &all, &row, &column)); column++)
        if (c->kind == FORMULA || c->look || s->rows[row].look)
            return 1;
    return 0;
}

char *sheet_as_text(const struct sheet *s, const struct area *a, int *n)
{
    struct output *o = new_output(-1);
    if (!o)
        return 0;
    for (int row = a->top; row <= a->bottom; row++) {
        for (int i = a->left; i <= a->right; i++) {
            const struct cell *c = sheet_cell(s, row, i);
            put(o, "\t", i > a->left);
            if (c)
                put_text(o, cell_shown(c, o->text, MOST_DIGITS));
        }
        put(o, "\n", a->bottom > a->top);
    }
    char *bytes = o->bytes;
    *n = o->n;
    if (o->failed) {
        free(bytes);
        bytes = 0;
    }
    free(o);
    return bytes;
}

/* ---- reading ------------------------------------------------------------ */

struct input {
    const char *path;           /* of a file, or null: it is in memory */
    int fd;                     /* or -1: what is there is all */
    const char *at, *end;
    int failed, has_nul;
    int loses;                  /* a line end in quotes, which is a blank
                                 * here, and so is a tab */
    int most, cut;              /* bytes of text, and something had more */
    int has_quotes, separator;
    int is_odd;                 /* not all numbers have the usual point */
    char bytes[PIECE];
    char text[CONTENT_SIZE];
};

static void end_reading(struct input *in)
{
    if (in->fd >= 0)
        close(in->fd);
    in->fd = -1;
}

/* Begin a file, or begin it again. */
static void begin_reading(struct input *in)
{
    end_reading(in);
    in->fd = open(in->path, O_RDONLY);
    in->failed |= in->fd < 0;
    in->at = in->end = in->bytes;
}

/* The next byte stays there. -1 at the end. */
static int look(struct input *in)
{
    if (in->at == in->end && in->fd >= 0) {
        int n = read(in->fd, in->bytes, PIECE);
        in->failed |= n < 0;
        in->at = in->bytes;
        in->end = in->at + max(n, 0);
        if (n <= 0)
            end_reading(in);
    }
    return in->at < in->end ? (unsigned char)*in->at : -1;
}

/* The next one that means something: a line end is always '\n', and all other
 * control characters are blanks. */
static int next(struct input *in)
{
    int c = look(in);
    if (c < 0)
        return c;
    in->at++;
    in->has_nul |= c == 0;
    if (c == '\r') {
        if (look(in) == '\n')
            in->at++;
        return '\n';
    }
    if (c >= ' ' || c == '\n' || c == in->separator)
        return c;
    in->loses = 1;
    return ' ';
}

static int add(struct input *in, int n, int c)
{
    if (n < in->most - 1)
        in->text[n++] = (char)c;
    return n;
}

/* Is all of it in UTF-8? If not, it is from an old Windows. */
static void make_utf8(struct input *in)
{
    char old[CONTENT_SIZE];
    const char *s = in->text;
    uint32_t c;
    int n = 0, size;
    while (*s && (size = utf8_get(s, 4, &c)))
        s += size;
    if (!*s)
        return;
    memcpy(old, in->text, sizeof(old));
    for (s = old; *s; s++) {
        char letter[4];
        c = (unsigned char)*s;
        if (c >= 0x80)
            next_letter(s, 1, 1, &c);
        size = c ? utf8_put(c, letter) : 0;
        if (n + size >= in->most) {
            in->cut = 1;
            break;
        }
        memcpy(in->text + n, letter, (size_t)size);
        n += size;
    }
    in->text[n] = '\0';
}

/* Up to a separator, the end of the line or that of the file, which is
 * returned. */
static int read_field(struct input *in)
{
    int n = 0, c;
    if (in->has_quotes && look(in) == '"') {
        in->at++;
        while ((c = next(in)) >= 0) {
            if (c == '"') {
                if (look(in) != '"')
                    break;
                in->at++;
            }
            in->loses |= c < ' ';
            n = add(in, n, c < ' ' ? ' ' : c);
        }
    }
    while ((c = next(in)) >= 0 && c != '\n' && c != in->separator)
        n = add(in, n, c);
    if (n == in->most - 1) {            /* too long: no half letter stays */
        in->cut = 1;
        while (n > 1 && (in->text[--n] & 0xC0) == 0x80)
            ;
    }
    in->text[n] = '\0';
    make_utf8(in);
    return c;
}

/* What separates the cells is in every line of the first piece, or else in most
 * of them. Its last line can be cut off: that only counts if it is the only
 * one. */
static void find_separator(struct sheet *s, struct input *in)
{
    static const char signs[] = "\t;,";
    int lines[3] = { 0 }, here[3] = { 0 }, in_quotes = 0, ends = 0, best = 2;
    look(in);
    const char *mark = in->at, *from = in->at;
    in->at += utf8_mark(mark, (unsigned)(in->end - mark));
    s->has_mark = in->at > mark;
    for (const char *p = from = in->at; p < in->end; p++) {
        in_quotes ^= *p == '"';
        for (int i = 0; i < 3 && !in_quotes; i++)
            here[i] |= *p == signs[i];
        if ((*p != '\n' && *p != '\r') || in_quotes)
            continue;
        s->is_dos |= *p == '\n' && p > from && p[-1] == '\r';
        ends++;
        for (int i = 0; i < 3; i++) {
            lines[i] += here[i];
            here[i] = 0;
        }
    }
    for (int i = 2; i >= 0; i--) {
        lines[i] += ends ? 0 : here[i];
        if (lines[i] > 0 && lines[i] >= lines[best])
            best = i;
    }
    s->separator = signs[best];
    in->separator = s->separator;
    in->most = TYPED_SIZE;
    in->has_quotes = 1;
}

/*
 * The point is a comma in all numbers, or in none: this goes through them once
 * before. Where semicolons separate, it usually is one, and a single 3,50 is
 * enough to be sure: then 24.12 is a day. Elsewhere it is what most of them
 * have.
 */
static void find_point(struct sheet *s, struct input *in)
{
    int points = 0, commas = 0, rows = 0, end, usual = in->separator == ';';
    do {
        end = read_field(in);
        char point = point_of(in->text);
        points += point == '.';
        commas += point == ',';
        rows += end == '\n';
    } while (end >= 0 && rows < ROWS);
    s->comma = commas ? usual || commas >= points : usual && !points;
    in->is_odd = (commas && points) || s->comma != usual;
}

/* What has the wrong point is a text, and stays what it is. Where nothing is
 * odd, 1.250 is more than a thousand if 3,50 is right, and 1,250 if 3.50 is;
 * but else nobody can tell. */
static enum reading_from from_table(const struct input *in, int comma)
{
    const char *s = in->text;
    return in->is_odd && *s != '=' && strchr(s, comma ? '.' : ',') &&
           !strchr(s, comma ? ',' : '.') ? IN_WORDS :
           comma ? IN_COMMA_TABLE : IN_TABLE;
}

/* The lines of a table. *size is how large it is. */
static enum loaded read_table(struct sheet *s, struct input *in,
                              struct area *size)
{
    enum loaded result = LOADED;
    int row = 0, column = 0, end;
    do {
        struct cell c;
        end = read_field(in);
        if (end < 0 && column == 0 && !*in->text)
            break;                      /* behind the last line */
        if (row == ROWS)
            return TOO_LARGE;
        if (column == COLUMNS) {
            result = TOO_LARGE;
        } else {
            if (!cell_read(s, &c, in->text, from_table(in, s->comma), 0))
                return TOO_LARGE;
            if (c.kind != EMPTY && !sheet_add(s, row, column, &c))
                return TOO_LARGE;
            size->right = max(size->right, column++);
        }
        size->bottom = row;
        if (end == '\n') {
            row++;
            column = 0;
        }
    } while (end >= 0);
    return result;
}

/* A line of a .sheet. 0 if there isn't enough memory, or -1 if it makes no
 * sense. */
static int use_line(struct sheet *s, const char *p)
{
    int row, column, width = 0, look = -1, n = read_place(p, &row, &column);
    struct cell c = { .kind = EMPTY, .shows = EMPTY };
    const char *more;
    p += n;
    if (!n)
        return -1;
    while (*p == ' ') {
        p++;
        if ((more = starts(p, "width "))) {
            for (; *more >= '0' && *more <= '9' && width < 10000; more++)
                width = width * 10 + *more - '0';
        } else {
            int word = PERCENTS;
            look = max(look, 0);
            for (; word > AS_TYPED && !more; word -= !more)
                more = starts(p, looks[word] + 1);
            if (!more && (more = starts(p, "bold")))
                word = IS_BOLD;
            else if (!more)
                more = starts(p, "plain");
            look |= word;
        }
        if (!more)
            return -1;
        p = more;
    }
    if (row < 0 || column < 0)
        return *p ? -1 : sheet_add_line(s, row, column, width, max(look, 0));
    if (*p++ != ':')
        return -1;
    if (*p == ' ')
        p++;
    if (!cell_read(s, &c, p, IN_SHEET, 0))
        return 0;
    c.look = (unsigned char)(look < 0 ? sheet_usual(s, row, column) : look);
    return sheet_add(s, row, column, &c);
}

static enum loaded read_lines(struct sheet *s, struct input *in)
{
    enum loaded result = LOADED;
    in->separator = '\n';
    in->most = CONTENT_SIZE;
    for (int end = 0, first = 1; end >= 0; first = 0) {
        end = read_field(in);
        const char *p = in->text + (first ? utf8_mark(in->text, 3) : 0);
        if (first) {
            p = starts(p, "octoos sheet ");
            int version = p ? parse_count(p) : -1;
            if (version < 1)
                return NO_SHEET;
            if (version > VERSION)
                return TOO_NEW;
            continue;
        }
        int done = *p ? use_line(s, p) : 1;
        if (!done)
            return TOO_LARGE;
        if (done < 0)
            result = NONSENSE;
    }
    return result;
}

enum loaded sheet_load(struct sheet *s, const char *path, int is_csv)
{
    struct input *in = malloc(sizeof(*in));
    struct area size = { 0, 0, -1, -1 };
    /* When the sheet has taken all the memory, something is left. */
    void *spare = malloc(65536);
    enum loaded result = NO_MEMORY;
    if (in && spare) {
        memset(in, 0, sizeof(*in));
        in->path = path;
        in->fd = -1;
        begin_reading(in);
        if (is_csv) {
            find_separator(s, in);
            find_point(s, in);
            begin_reading(in);
            find_separator(s, in);
            result = read_table(s, in, &size);
            s->loses = in->loses;
        } else {
            result = read_lines(s, in);
        }
        end_reading(in);
        if (in->failed)
            result = FAILED;
        else if (in->has_nul)
            result = NO_SHEET;
        else if (in->cut && result == LOADED)
            result = TOO_LARGE;
    }
    free(spare);
    free(in);
    return result;
}

struct sheet *sheet_from_text(const char *text, int n, struct area *a)
{
    struct input *in = malloc(sizeof(*in));
    struct sheet *s = in ? sheet_new() : 0;
    enum loaded result = NO_MEMORY;
    *a = (struct area){ 0, 0, 0, 0 };
    if (s) {
        memset(in, 0, sizeof(*in));
        in->fd = -1;
        in->at = text;
        in->end = text + n;
        in->separator = '\t';
        in->most = TYPED_SIZE;
        find_point(s, in);
        in->at = text;
        result = read_table(s, in, a);
        if (result != LOADED) {
            sheet_free(s);
            s = 0;
        }
    }
    free(in);
    return s;
}
