#include "../math.h"
#include "draw.h"
#include "letter.h"
#include "sheet.h"

/* What a cell contains, from text and back; and formulas, which calculate. */

/*
 * A formula is kept as a row of tokens in the order in which they are typed:
 * so the text comes out again, and references can change without any of the
 * rest. T_END is the last one.
 */
enum token {
    T_END,
    T_NUMBER,                   /* 8: a double */
    T_TEXT, T_NAME,             /* 1: how many bytes, and these, with a NUL. The
                                 * second is one that nobody knows */
    T_FALSE, T_TRUE,
    T_CELL, T_RANGE,            /* 3, or twice 3: see reference_at */
    T_LOST_CELL, T_LOST_RANGE,  /* the same, but that is gone */
    T_MINUS_SIGN, T_PLUS_SIGN, T_PERCENT,
    T_OPEN, T_CLOSE, T_COMMA, T_SEMICOLON,
    T_EQUAL, T_UNEQUAL, T_BELOW, T_NOT_ABOVE, T_ABOVE, T_NOT_BELOW,
    T_JOIN, T_PLUS, T_MINUS, T_TIMES, T_DIVIDE, T_POWER,
    T_FUNCTION                  /* + which, with its bracket */
};
/* All that is typed for a formula with so many bytes fits into CONTENT_SIZE:
 * no token is more than 8 times as long in letters. */
#define TOKENS_MOST 250
#define DEPTH       16          /* brackets in one another */

enum function {
    SUM, AVERAGE, MIN, MAX, COUNT, PRODUCT, AND, OR,    /* of many cells */
    IF, NOT, ROUND, INT, ABS, SQRT, MOD, PI, EXP, LN, LOG10, SIN, COS, TAN,
    UNKNOWN,                    /* after a T_NAME */
    GROUP                       /* only brackets */
};
#define ANY 255
static const struct {
    char name[8];
    unsigned char least, most;  /* arguments */
} functions[] = {
    { "SUM", 1, ANY }, { "AVERAGE", 1, ANY }, { "MIN", 1, ANY },
    { "MAX", 1, ANY }, { "COUNT", 1, ANY }, { "PRODUCT", 1, ANY },
    { "AND", 1, ANY }, { "OR", 1, ANY },
    { "IF", 2, 3 }, { "NOT", 1, 1 }, { "ROUND", 2, 2 }, { "INT", 1, 1 },
    { "ABS", 1, 1 }, { "SQRT", 1, 1 }, { "MOD", 2, 2 }, { "PI", 0, 0 },
    { "EXP", 1, 1 }, { "LN", 1, 1 }, { "LOG10", 1, 1 }, { "SIN", 1, 1 },
    { "COS", 1, 1 }, { "TAN", 1, 1 }, { "", 0, ANY }, { "", 1, 1 },
};

/* By enum mistake. */
static const char *const mistakes[] = {
    "#DIV/0!", "#VALUE!", "#REF!", "#NAME?", "#NUM!", "#LOOP!", "#NUM!"
};
static const char *const truths[] = { "FALSE", "TRUE" };

static const char signs[][3] = {
    [T_MINUS_SIGN] = "-", [T_PLUS_SIGN] = "+", [T_PERCENT] = "%",
    [T_OPEN] = "(", [T_CLOSE] = ")", [T_COMMA] = ",", [T_SEMICOLON] = ";",
    [T_EQUAL] = "=", [T_UNEQUAL] = "<>", [T_BELOW] = "<",
    [T_NOT_ABOVE] = "<=", [T_ABOVE] = ">", [T_NOT_BELOW] = ">=",
    [T_JOIN] = "&", [T_PLUS] = "+", [T_MINUS] = "-", [T_TIMES] = "*",
    [T_DIVIDE] = "/", [T_POWER] = "^",
};

struct formula {
    struct cell *up;            /* this one waits for it */
    unsigned round;             /* when it was begun: see sheet_calculate */
    short row, column;          /* so far in the area at `at`, or -1 */
    unsigned char at;
    enum { LOOKING, WORKING, READY } state : 8;
    unsigned char size;         /* of the tokens */
    char *text;                 /* if that is the result */
    unsigned char tokens[];
};

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int is_letter(char c)
{
    return (lower(c) >= 'a' && lower(c) <= 'z') || c == '_' || c & 0x80;
}

/* ---- numbers ------------------------------------------------------------ */

/* As the rest of OctoOS shows them: 1e20 and not 1e+20, and digits rather than
 * that up to a million billions. What is before the point is always all
 * there. */
static void write_number(char to[NUMBER_TEXT], double v, int digits)
{
    char all[DOUBLE_TEXT], *from = all;
    int large = fabs(v) >= 1 && fabs(v) < 1e15;
    double_text(all, v == 0 ? 0 : v, 'g', digits);      /* no -0 */
    if (large && strchr(all, 'e'))
        double_text(all, v, 'f', 0);
    while ((*to = *from++)) {
        if (*to++ != 'e')
            continue;
        if (*from++ == '-')
            *to++ = '-';
        while (*from == '0')
            from++;
    }
}

/* All digits that make a difference, for v or for v percent. */
static void write_exact(char to[NUMBER_TEXT], double v, int percent)
{
    for (int digits = 15; digits <= 17; digits++) {
        write_number(to, percent ? v * 100 : v, digits);
        /* This has to be a double, too: the CPU calculates with more. */
        double again = strtod(to, 0) / (percent ? 100 : 1);
        if (again == v)
            break;
    }
}

/* Is there one of these signs before every three digits, and nowhere else?
 * Nobody writes that with an exponent. */
static int in_groups(const char *s, const char *end, char sign, int count)
{
    int size = (int)(end - s), first = size % 4;
    if (size / 4 != count || !first || *s == '0' || lower(*end) == 'e')
        return 0;
    for (; first < size; first += 4)
        if (s[first] != sign)
            return 0;
    return 1;
}

/* Digits up to `end`, perhaps with an exponent. The point can be given: '.' or
 * ','. If it is 0, a comma is one as well, but 1,250 is more than a thousand,
 * and where there are commas and points, the last one is it. 0 if this isn't a
 * number. */
static int read_digits(const char *s, const char *end, char point, double *v)
{
    char clean[64], between = 0;
    int n = 0, points = 0, others = 0;
    const char *e = s, *last = s;
    if (end - s >= (int)sizeof(clean))
        return 0;
    for (; e < end && lower(*e) != 'e'; e++) {
        if (*e == '.' || *e == ',')
            last = e;
        else if (!is_digit(*e))
            return 0;
        points += *e == '.';
        others += *e == ',';
    }
    if (!point)
        point = points ? *last : others && !in_groups(s, e, ',', others) ? ','
                                                                         : '.';
    if (point == ',') {
        int commas = others;
        others = points;
        points = commas;
    }
    between = point == '.' ? ',' : '.';
    if (points > 1 || (others && !in_groups(s, points ? last : e, between,
                                            others)))
        return 0;
    for (; s < end; s++)
        if (*s != between)
            clean[n++] = *s == ',' ? '.' : *s;
    clean[n] = '\0';
    *v = strtod(clean, &last);
    return last != clean && !*last;
}

/* Not what begins with 0 and another digit, or has more digits than a double:
 * then it is the number of a house, a telephone or an account, and all of it
 * has to stay. */
static int is_code(const char *s, const char *end)
{
    int n = 0;
    while (s + n < end && is_digit(s[n]))
        n++;
    return (n > 1 && *s == '0') || (n > 15 && s + n == end);
}

/* What a text means, if it isn't a formula: EMPTY, NUMBER, PERCENT, LOGICAL or
 * TEXT. */
static enum kind kind_of(const char *s, char point, double *v)
{
    char text[64], *from = text, *end;
    int n = (int)strlen(s), percent = 0;
    while (n > 0 && s[n - 1] == ' ')
        n--;
    for (; n > 0 && *s == ' '; s++)
        n--;
    if (n == 0)
        return EMPTY;
    if (n >= (int)sizeof(text))
        return TEXT;
    memcpy(text, s, (size_t)n);
    text[n] = '\0';
    for (int i = 0; i < 2; i++) {
        *v = i;
        if (compare(text, truths[i]) == 0)
            return LOGICAL;
    }
    from += *text == '-';
    end = text + n;
    if (end[-1] == '%') {
        percent = 1;
        for (end--; end > from && end[-1] == ' '; end--)
            ;
    }
    if (is_code(from, end) || !read_digits(from, end, point, v) ||
        isinf(*v))
        return TEXT;
    *v = percent ? *v / 100 : *v;
    *v = from > text && *v != 0 ? -*v : *v;
    return percent ? PERCENT : NUMBER;
}

char point_of(const char *s)
{
    double v;
    if (!strchr(s, '.') && !strchr(s, ','))
        return 0;
    enum kind kind = kind_of(s, '.', &v);
    return kind == kind_of(s, ',', &v) ? 0 : kind == TEXT ? ',' : '.';
}

/* ---- places ------------------------------------------------------------- */

void column_name(char to[4], int column)
{
    if (column >= 26)
        *to++ = (char)('A' + column / 26 - 1);
    *to++ = (char)('A' + column % 26);
    *to = '\0';
}

void cell_name(char to[8], int row, int column)
{
    char name[4];
    column_name(name, column);
    snprintf(to, 8, "%s%d", name, row + 1);
}

int read_place(const char *s, int *row, int *column)
{
    int n = 0, letters = 0, number = 0;
    for (; lower(s[n]) >= 'a' && lower(s[n]) <= 'z' && n < 3; n++)
        letters = letters * 26 + lower(s[n]) - 'a' + 1;
    int digits = s[n] != '0';
    for (; digits && is_digit(s[n]) && number <= ROWS; n++)
        number = number * 10 + s[n] - '0';
    *row = number - 1;
    *column = letters - 1;
    return letters <= COLUMNS && number <= ROWS ? n : 0;
}

/*
 * A reference to a cell or an area, as it is in a token: for each end of it one
 * byte for the column and two for the row, which has two bits more: where
 * there is a $.
 */
#define FIXED_COLUMN 0x4000
#define FIXED_ROW    0x8000

/* One direction: from the first to the last one, and which has a $. */
struct side {
    int first, last, first_fixed, last_fixed;
};
struct reference {
    struct side rows, columns;
};

static void read_end(const unsigned char *t, int *row, int *column,
                     int *row_fixed, int *column_fixed)
{
    int word = t[1] | t[2] << 8;
    *column = t[0];
    *row = word & 0x3FFF;
    *row_fixed = word & FIXED_ROW;
    *column_fixed = word & FIXED_COLUMN;
}

static void write_end(unsigned char *t, int row, int column, int row_fixed,
                      int column_fixed)
{
    int word = row | row_fixed | column_fixed;
    t[0] = (unsigned char)column;
    t[1] = (unsigned char)word;
    t[2] = (unsigned char)(word >> 8);
}

static int is_range(const unsigned char *t)
{
    return *t == T_RANGE || *t == T_LOST_RANGE;
}

static struct reference reference_at(const unsigned char *t)
{
    struct reference r;
    struct side *y = &r.rows, *x = &r.columns;
    read_end(t + 1, &y->first, &x->first, &y->first_fixed, &x->first_fixed);
    read_end(t + (is_range(t) ? 4 : 1), &y->last, &x->last, &y->last_fixed,
             &x->last_fixed);
    return r;
}

static struct area area_at(const unsigned char *t)
{
    struct reference r = reference_at(t);
    return (struct area){ r.rows.first, r.columns.first, r.rows.last,
                          r.columns.last };
}

/* B9:B2 is B2:B9. */
static void put_in_order(struct side *s)
{
    struct side old = *s;
    if (s->first > s->last)
        *s = (struct side){ old.last, old.first, old.last_fixed,
                            old.first_fixed };
}

static void write_reference(unsigned char *t, struct reference *r)
{
    put_in_order(&r->rows);
    put_in_order(&r->columns);
    write_end(t + 1, r->rows.first, r->columns.first, r->rows.first_fixed,
              r->columns.first_fixed);
    if (is_range(t))
        write_end(t + 4, r->rows.last, r->columns.last, r->rows.last_fixed,
                  r->columns.last_fixed);
}

/* A name such as $B$4, if that is all of a word. Returns its length, or 0. */
static int read_cell(const char *s, unsigned char end[3])
{
    char name[8];
    int n = 0, size = 0, row, column, fixed[2] = { 0, 0 };
    for (; (is_digit(s[n]) || is_letter(s[n]) || s[n] == '$'); n++) {
        if (s[n] != '$' && size < 7)
            name[size++] = s[n];
        else if (s[n] == '$' && (n == 0 || (is_letter(s[n - 1]) &&
                                           is_digit(s[n + 1]))))
            fixed[n > 0] = 1;
        else
            return 0;
    }
    name[size] = '\0';
    if (read_place(name, &row, &column) != size || row < 0 || column < 0 ||
        size == 0)
        return 0;
    write_end(end, row, column, fixed[1] ? FIXED_ROW : 0,
              fixed[0] ? FIXED_COLUMN : 0);
    return n;
}

/* ---- from a text to tokens ---------------------------------------------- */

struct reading {
    const char *text, *at;
    unsigned char tokens[TOKENS_MOST + 1];
    int n;
    int typed, has_semicolon;
    unsigned char open[DEPTH], count[DEPTH];    /* brackets, and how many
                                                 * arguments they have */
    int depth;
    struct problem *wrong;
};

/* Always 0. Only the first one counts. */
static int problem(struct reading *r, const char *at, const char *what)
{
    if (r->wrong && !*r->wrong->text) {
        snprintf(r->wrong->text, sizeof(r->wrong->text), "%s", what);
        r->wrong->at = (int)(at - r->text);
    }
    return 0;
}

static int add_token(struct reading *r, int token, const void *data, int n)
{
    if (r->n + 1 + n >= TOKENS_MOST)
        return problem(r, r->at, "This formula is too long.");
    r->tokens[r->n++] = (unsigned char)token;
    memcpy(r->tokens + r->n, data, (size_t)n);
    r->n += n;
    return 1;
}

/* A text, or a name that nobody knows. */
static int add_bytes(struct reading *r, int token, const char *s, int n)
{
    unsigned char bytes[TOKENS_MOST + 2];
    n = min(n, TOKENS_MOST);            /* that is too long */
    bytes[0] = (unsigned char)(n + 1);
    memcpy(bytes + 1, s, (size_t)n);
    bytes[n + 1] = '\0';
    return add_token(r, token, bytes, n + 2);
}

static void skip_blanks(struct reading *r)
{
    while (*r->at == ' ')
        r->at++;
}

/* It is the next one. */
static int open_bracket(struct reading *r, int function)
{
    if (r->depth == DEPTH)
        return problem(r, r->at, "There are too many brackets in one "
                       "another.");
    r->at++;
    r->open[r->depth] = (unsigned char)function;
    r->count[r->depth++] = 0;
    return add_token(r, function == GROUP ? T_OPEN : T_FUNCTION + function,
                     "", 0);
}

/* All arguments have been counted. */
static int close_bracket(struct reading *r)
{
    int function = r->open[--r->depth], n = r->count[r->depth];
    int least = functions[function].least, most = functions[function].most;
    char text[60];
    if (n < least || n > most) {
        int wants = n < least ? least : most;
        snprintf(text, sizeof(text), "%s needs %s%d value%s.",
                 functions[function].name, least == most ? "" :
                 n < least ? "at least " : "at most ", wants,
                 wants == 1 ? "" : "s");
        return problem(r, r->at, text);
    }
    return add_token(r, T_CLOSE, "", 0);
}

static int in_function(const struct reading *r)
{
    int i = r->depth;
    while (i > 0 && r->open[i - 1] == GROUP)
        i--;
    return i > 0;
}

/* Between the arguments of a function, a comma is only a point if they are
 * separated by something else. */
static int read_number(struct reading *r)
{
    const char *s = r->at, *end = s;
    int comma = r->has_semicolon || !in_function(r);
    double v;
    while (is_digit(*end) || *end == '.' ||
           (comma && *end == ',' && is_digit(end[1])))
        end++;
    if (lower(*end) == 'e' &&
        is_digit(end[1 + (end[1] == '-' || end[1] == '+')]))
        for (end += 2; is_digit(*end); end++)
            ;
    if (!read_digits(s, end, 0, &v))
        return problem(r, s, "This isn't a number.");
    if (isinf(v))
        return problem(r, s, "This number is too large.");
    r->at = end;
    return add_token(r, T_NUMBER, &v, sizeof(v));
}

static int read_string(struct reading *r)
{
    char text[TOKENS_MOST];
    const char *s = r->at + 1;
    int n = 0;
    for (; *s && (*s != '"' || s[1] == '"'); s++) {
        if (n < (int)sizeof(text))
            text[n++] = *s;
        s += *s == '"';
    }
    if (!*s)
        return problem(r, r->at, "This text has no \" at its end.");
    if (!add_bytes(r, T_TEXT, text, n))
        return 0;
    r->at = s + 1;
    return 1;
}

/* A cell, an area, a function, or nothing that is known. */
static int read_word(struct reading *r)
{
    const char *s = r->at;
    unsigned char t[7];
    char name[40], text[80];
    int n = read_cell(s, t + 1), more = 0, function = 0;
    if (n) {
        const char *next = s + n;
        while (*next == ' ')
            next++;
        if (*next == ':') {
            for (next++; *next == ' '; next++)
                ;
            more = read_cell(next, t + 4);
        }
        t[0] = more ? T_RANGE : T_CELL;
        r->at = more ? next + more : s + n;
        struct reference both = reference_at(t);
        write_reference(t, &both);
        return add_token(r, t[0], t + 1, more ? 6 : 3);
    }
    while (is_letter(s[n]) || is_digit(s[n]) || s[n] == '$')
        n++;
    snprintf(name, (size_t)min(n + 1, sizeof(name)), "%s", s);
    for (int i = 0; i < 2; i++) {
        if (compare(name, truths[i]) == 0) {
            r->at = s + n;
            return add_token(r, i ? T_TRUE : T_FALSE, "", 0);
        }
    }
    while (function < UNKNOWN &&
           compare(name, functions[function].name) != 0)
        function++;
    r->at = s + n;
    skip_blanks(r);
    int is_call = *r->at == '(';
    if (function < UNKNOWN && !is_call) {
        snprintf(text, sizeof(text), "%s needs a bracket.", name);
        return problem(r, s + n, text);
    }
    if (function == UNKNOWN) {
        snprintf(text, sizeof(text), is_call ? "There is no function %s."
                                             : "“%s” means nothing here.",
                 name);
        if (r->typed)
            return problem(r, s, text);
        if (!add_bytes(r, T_NAME, s, n))
            return 0;
    }
    return !is_call || open_bracket(r, function);
}

/* What can stand where a value has to be. *ready is 1 if it is there then. */
static int read_value(struct reading *r, int *ready)
{
    static const unsigned char nowhere[3];
    const char *s = r->at, *gone = starts(s, "#ref!");
    int before = r->depth;
    *ready = 1;
    if (*s == '-' || *s == '+') {
        *ready = 0;
        r->at++;
        return add_token(r, *s == '-' ? T_MINUS_SIGN : T_PLUS_SIGN, "", 0);
    }
    if (*s == '(') {
        *ready = 0;
        return open_bracket(r, GROUP);
    }
    if (*s == '"')
        return read_string(r);
    if (is_digit(*s) || *s == '.')
        return read_number(r);
    if (gone) {
        r->at = gone;
        return add_token(r, T_LOST_CELL, nowhere, 3);
    }
    if (is_letter(*s) || *s == '$') {
        if (!read_word(r))
            return 0;
        if (r->depth == before)
            return 1;
        /* PI() */
        skip_blanks(r);
        *ready = *r->at == ')' && functions[r->open[before]].least == 0;
        r->at += *ready;
        return !*ready || close_bracket(r);
    }
    return problem(r, s, *s && !strchr("),;%^*/&=<>", *s)
                   ? "This sign means nothing here."
                   : "Something is missing here.");
}

/* What can stand behind a value. *ready is 0 if another one has to follow. */
static int read_sign(struct reading *r, int *ready)
{
    const char *s = r->at;
    *ready = *s == ')' || *s == '%' || !*s;
    if (!*s || *s == ')') {             /* at the end, all are closed */
        if (!r->depth)
            return problem(r, s, "There is no ( for this.");
        r->count[r->depth - 1]++;
        if (!close_bracket(r))
            return 0;
        r->at += *s == ')';
        return 1;
    }
    if (*s == '%') {
        r->at++;
        return add_token(r, T_PERCENT, "", 0);
    }
    if (*s == ',' || *s == ';') {
        if (!r->depth || r->open[r->depth - 1] == GROUP)
            return problem(r, s, "This can only stand between the values of a "
                           "function.");
        if (r->count[r->depth - 1] < ANY - 1)
            r->count[r->depth - 1]++;
        r->at++;
        /* All of them are the same: or a comma could become a point. */
        return add_token(r, r->has_semicolon ? T_SEMICOLON : T_COMMA, "", 0);
    }
    int token = T_END;                  /* the longest: <= and not < */
    for (int i = T_EQUAL; i <= T_POWER; i++) {
        const char *after = starts(s, signs[i]);
        if (after && after > r->at) {
            r->at = after;
            token = i;
        }
    }
    return token ? add_token(r, token, "", 0) :
           problem(r, s, "Something such as + is missing here.");
}

/* A sheet with formulas needs this to calculate. */
static int has_work(struct sheet *s);

/* The text begins with "=". Returns 1, 0 or -1, as cell_read does. */
static int read_formula(struct sheet *s, struct cell *c, const char *text,
                        int typed, struct problem *wrong)
{
    struct reading r = { .text = text, .at = text + 1, .typed = typed,
                         .wrong = wrong };
    int ready = 0, ok = 1, in_text = 0;
    if (wrong)
        *wrong->text = '\0';
    for (const char *p = text; *p; p++) {
        in_text ^= *p == '"';
        r.has_semicolon |= *p == ';' && !in_text;
    }
    do {
        skip_blanks(&r);
        ok = ready ? read_sign(&r, &ready) : read_value(&r, &ready);
        skip_blanks(&r);
    } while (ok && (*r.at || r.depth || !ready));
    if (!ok || !add_token(&r, T_END, "", 0))
        return -1;
    c->formula = sheet_take(s, (int)sizeof(*c->formula) + r.n);
    if (!c->formula || !has_work(s)) {
        sheet_give(s, c->formula, (int)sizeof(*c->formula) + r.n);
        return 0;
    }
    *c->formula = (struct formula){ .size = (unsigned char)r.n };
    memcpy(c->formula->tokens, r.tokens, (size_t)r.n);
    c->kind = FORMULA;
    return 1;
}

/* ---- from tokens to a text ---------------------------------------------- */

/* With all that belongs to it. */
static int token_size(const unsigned char *t)
{
    switch (*t) {
    case T_NUMBER:
        return 9;
    case T_TEXT:
    case T_NAME:
        return 2 + t[1];
    case T_CELL:
    case T_LOST_CELL:
        return 4;
    case T_RANGE:
    case T_LOST_RANGE:
        return 7;
    }
    return 1;
}

static char *write_cell(char *to, int row, int column, int row_fixed,
                        int column_fixed)
{
    char name[4];
    column_name(name, column);
    snprintf(to, 12, "%s%s%s%d", column_fixed ? "$" : "", name,
             row_fixed ? "$" : "", row + 1);
    return to + strlen(to);
}

static void write_formula(const struct formula *f, char to[CONTENT_SIZE])
{
    struct reference r;
    double v;
    *to++ = '=';
    for (const unsigned char *t = f->tokens; *t; t += token_size(t)) {
        *to = '\0';
        switch (*t) {
        case T_NUMBER:
            memcpy(&v, t + 1, sizeof(v));
            write_exact(to, v, 0);
            break;
        case T_TEXT:
            *to++ = '"';
            for (const unsigned char *p = t + 2; *p; p++) {
                if (*p == '"')
                    *to++ = '"';
                *to++ = (char)*p;
            }
            memcpy(to, "\"", 2);
            break;
        case T_NAME:
            memcpy(to, t + 2, t[1]);
            break;
        case T_FALSE:
        case T_TRUE:
            snprintf(to, 6, "%s", truths[*t == T_TRUE]);
            break;
        case T_CELL:
        case T_RANGE:
            r = reference_at(t);
            to = write_cell(to, r.rows.first, r.columns.first,
                            r.rows.first_fixed, r.columns.first_fixed);
            if (*t == T_CELL)
                break;
            *to++ = ':';
            to = write_cell(to, r.rows.last, r.columns.last,
                            r.rows.last_fixed, r.columns.last_fixed);
            break;
        case T_LOST_CELL:
        case T_LOST_RANGE:
            snprintf(to, 6, "%s", mistakes[GONE]);
            break;
        default:
            if (*t >= T_FUNCTION)
                snprintf(to, 12, "%s(", functions[*t - T_FUNCTION].name);
            else
                snprintf(to, 3, "%s", signs[*t]);
        }
        to += strlen(to);
    }
    *to = '\0';
}

/* ---- references that change --------------------------------------------- */

/* One direction of it. 0 if nothing is left. */
static int shift_side(struct side *s, int most, int in_rows,
                      const struct shift *how)
{
    int by = how->how == COPIED ? (in_rows ? how->rows : how->columns)
                                : how->by;
    if (s->first == 0 && s->last == most)
        return 1;                       /* all of a row or a column stays so */
    if (how->how == COPIED) {
        s->first += s->first_fixed ? 0 : by;
        s->last += s->last_fixed ? 0 : by;
        return s->first >= 0 && s->last >= 0 && s->first <= most &&
               s->last <= most;
    }
    if (how->how != (in_rows ? MOVED_ROWS : MOVED_COLUMNS))
        return 1;
    if (by > 0) {
        /* What is pushed out at the end is gone. */
        s->first += s->first >= how->at ? by : 0;
        s->last += s->last >= how->at ? by : 0;
        if (s->last > most)
            s->last = how->at + by > most ? how->at - 1 : most;
        return s->first <= s->last;
    }
    int next = how->at - by;            /* the first one that stays */
    s->first = s->first >= next ? s->first + by : min(s->first, how->at);
    s->last = s->last >= next ? s->last + by : min(s->last, how->at - 1);
    return s->first <= s->last;
}

static void shift_tokens(unsigned char *t, const struct shift *how)
{
    for (; *t; t += token_size(t)) {
        if (*t != T_CELL && *t != T_RANGE)
            continue;
        struct reference r = reference_at(t);
        struct side *y = &r.rows, *x = &r.columns;
        const struct area *a = &how->from;
        if (how->how == TAKEN) {
            if (y->first < a->top || y->last > a->bottom ||
                x->first < a->left || x->last > a->right)
                continue;
            /* Whole rows and columns end at the same place as before. */
            y->first = min(y->first + how->rows, ROWS - 1);
            y->last = min(y->last + how->rows, ROWS - 1);
            x->first = min(x->first + how->columns, COLUMNS - 1);
            x->last = min(x->last + how->columns, COLUMNS - 1);
        } else if (!shift_side(y, ROWS - 1, 1, how) ||
                   !shift_side(x, COLUMNS - 1, 0, how)) {
            *t = *t == T_CELL ? T_LOST_CELL : T_LOST_RANGE;
            continue;
        }
        write_reference(t, &r);
    }
}

int formula_shift(struct formula *f, const struct shift *how)
{
    unsigned char before[TOKENS_MOST];
    memcpy(before, f->tokens, f->size);
    shift_tokens(f->tokens, how);
    return memcmp(before, f->tokens, f->size) != 0;
}

int formula_prepare(const struct formula *f, const struct shift *how,
                    struct formula *to)
{
    unsigned char t[TOKENS_MOST];
    struct shift back = *how;
    back.rows = -how->rows;
    back.columns = -how->columns;
    back.by = -how->by;
    memcpy(t, f->tokens, f->size);
    shift_tokens(t, how);
    shift_tokens(t, &back);
    if (to)
        memcpy(to->tokens, t, f->size);
    return memcmp(t, f->tokens, f->size) != 0;
}

/* ---- the contents of a cell --------------------------------------------- */

int formula_size(const struct formula *f)
{
    return (int)sizeof(*f) + f->size;
}

static void lose_text(struct sheet *s, struct formula *f)
{
    if (f->text)
        sheet_give(s, f->text, (int)strlen(f->text) + 1);
    f->text = 0;
}

void formula_lose(struct sheet *s, struct formula *f)
{
    lose_text(s, f);
    sheet_give(s, f, formula_size(f));
}

int formula_copy(struct sheet *s, const struct cell *from, struct cell *to)
{
    struct formula *f = sheet_take(s, formula_size(from->formula));
    if (!f || !has_work(s)) {
        sheet_give(s, f, formula_size(from->formula));
        return 0;
    }
    memcpy(f, from->formula, (size_t)formula_size(from->formula));
    f->round = 0;
    f->text = 0;
    to->formula = f;
    to->shows = EMPTY;                  /* until it is calculated */
    return 1;
}

static int put_text(struct sheet *s, struct cell *c, const char *text)
{
    c->kind = c->shows = TEXT;
    return (c->text = sheet_text(s, text)) != 0;
}

int cell_read(struct sheet *s, struct cell *c, const char *text,
              enum reading_from from, struct problem *wrong)
{
    *c = (struct cell){ .kind = EMPTY, .shows = EMPTY };
    if (*text == '\'' && from <= IN_SHEET)
        return put_text(s, c, text + 1);
    if (*text == '=') {
        int done = read_formula(s, c, text, from == TYPED, wrong);
        return done < 0 && from != TYPED ? put_text(s, c, text) : done;
    }
    enum kind kind = kind_of(text, from == IN_COMMA_TABLE ? ',' :
                             from == IN_TABLE ? '.' : 0, &c->number);
    if (kind == TEXT || from == IN_WORDS)
        return put_text(s, c, text);
    c->kind = c->shows = (unsigned char)kind;
    return 1;
}

void cell_content(const struct cell *c, char to[CONTENT_SIZE])
{
    double v;
    *to = '\0';
    switch (c->kind) {
    case NUMBER:
    case PERCENT:
        write_exact(to, c->number, c->kind == PERCENT);
        if (is_code(to + (*to == '-'), to + strlen(to)))
            memcpy(to + strlen(to), ".0", 3);   /* or it would be a text */
        if (c->kind == PERCENT)
            memcpy(to + strlen(to), "%", 2);
        break;
    case LOGICAL:
        snprintf(to, CONTENT_SIZE, "%s", truths[c->number != 0]);
        break;
    case FORMULA:
        write_formula(c->formula, to);
        break;
    case TEXT:
        snprintf(to, CONTENT_SIZE, "%s%s", strchr("='", *c->text) ||
                 kind_of(c->text, 0, &v) != TEXT ? "'" : "", c->text);
    }
}

const char *cell_string(const struct cell *c)
{
    const char *text = c->kind == FORMULA ? c->formula->text : c->text;
    return c->shows == TEXT && text ? text : "";
}

/* With so many digits after the point. */
static void write_fixed(char to[DOUBLE_TEXT], double v, int digits)
{
    v = round_to(v, digits);
    double_text(to, v == 0 ? 0 : v, 'f', digits);
}

const char *cell_shown(const struct cell *c, char to[DOUBLE_TEXT], int digits)
{
    int look = c->look & NUMBER_LOOK, percent = c->shows == PERCENT;
    double v = c->number;
    if (c->shows == LOGICAL || c->shows == MISTAKE)
        return (c->shows == LOGICAL ? truths : mistakes)[(int)v];
    if (c->shows != NUMBER && !percent)
        return cell_string(c);
    if (look)
        percent = look == PERCENTS;
    v = percent ? v * 100 : v;
    if (look)
        write_fixed(to, v, look == CENTS ? 2 : 0);
    else
        write_number(to, v, digits);
    if (percent)
        memcpy(to + strlen(to), "%", 2);
    return to;
}

int formula_blames(const struct sheet *s, const struct cell *c, int *row,
                   int *column)
{
    if (c->kind != FORMULA)
        return 0;
    for (const unsigned char *t = c->formula->tokens; *t; t += token_size(t)) {
        if (*t != T_CELL && *t != T_RANGE)
            continue;
        struct area a = area_at(t);
        const struct cell *other;
        for (*row = a.top, *column = a.left;
             (other = sheet_next(s, &a, row, column)); ++*column)
            if (other->shows == MISTAKE)
                return 1;
    }
    return 0;
}

/* ---- calculating -------------------------------------------------------- */

/*
 * After each change, every formula is calculated once: a round. First it looks
 * at all cells that it needs. One of them that isn't ready comes before it, and
 * knows who waits for it: so no function has to call itself, and there is no
 * limit to how many formulas need each other. If one is needed that is waiting
 * already, they go in a circle. Then the tokens are worked through.
 *
 * It can be interrupted at any place, and goes on there, or after a change from
 * the beginning.
 */
struct value {
    enum kind kind;             /* FORMULA stands for an area */
    union {
        double number;
        const char *text;
        struct {
            short top, bottom;
            unsigned char left, right;
        };
    };
};

/* A bracket that is open. */
struct bracket {
    unsigned char function;
    unsigned char minus;        /* as in struct work: what stood before it */
    unsigned char signs;        /* so many were waiting when it opened */
    short first;                /* of its arguments: a place in values */
    int count;                  /* of what was in its arguments so far; */
    int mistake;                /* the first one there, + 1; */
    double best;                /* the least or the most of it, */
    double all;                 /* the sum without signs, */
    long double sum;            /* and the sum or the product */
};

#define VALUES (DEPTH * 8 + 8)
struct work {
    int at;                     /* in the tokens */
    int minus;                  /* signs before the next value: 0, 1 if that
                                 * makes it negative, or 2 */
    struct value values[VALUES];
    int count;
    unsigned char signs[DEPTH * 5 + 5];
    int waiting;
    struct bracket brackets[DEPTH + 1];
    int depth;
    int row, column;            /* so far in an area, or -1 */
    char texts[2 * RESULT_SIZE];
    int used;
};

static int has_work(struct sheet *s)
{
    if (!s->work)
        s->work = sheet_take(s, sizeof(*s->work));
    return s->work != 0;
}

/* These put something else in the place of a value. */
static void set_number(struct value *v, double x)
{
    v->kind = isnan(x) || isinf(x) ? MISTAKE : NUMBER;
    v->number = v->kind == MISTAKE ? NO_RESULT : x == 0 ? 0 : x;
}

static void set_truth(struct value *v, int x)
{
    v->kind = LOGICAL;
    v->number = x != 0;
}

static void set_mistake(struct value *v, int which)
{
    v->kind = MISTAKE;
    v->number = which;
}

static void set_cell(struct value *v, const struct cell *c)
{
    v->kind = !c ? EMPTY : c->shows == PERCENT ? NUMBER : c->shows;
    if (v->kind == TEXT)
        v->text = cell_string(c);
    else
        v->number = c ? c->number : 0;
}

/* An area of one cell is what is in there. */
static void make_single(const struct sheet *s, struct value *v)
{
    if (v->kind != FORMULA)
        return;
    if (v->top != v->bottom || v->left != v->right)
        set_mistake(v, WRONG_KIND);
    else
        set_cell(v, sheet_cell(s, v->top, v->left));
}

/* 0 if it is a mistake then. */
static int make_number(const struct sheet *s, struct value *v)
{
    double x = 0;
    make_single(s, v);
    if (v->kind == TEXT) {
        enum kind kind = kind_of(v->text, 0, &x);
        if (kind == TEXT || kind == EMPTY)
            set_mistake(v, WRONG_KIND);
    } else if (v->kind != EMPTY) {
        x = v->number;
    }
    if (v->kind == MISTAKE)
        return 0;
    v->kind = NUMBER;
    v->number = x;
    return 1;
}

static double larger(double a, double b)
{
    return a > b ? a : b;
}

/* 0.1 + 0.2 - 0.3 isn't quite 0, as a double can't say these numbers exactly.
 * What is so much smaller than the numbers that it comes from means 0. */
static double without_rest(double v, double largest)
{
    return fabs(v) < largest * 0x1p-50 && v != floor(v) ? 0 : v;
}

static double plus(double a, double b)
{
    return without_rest(a + b, larger(fabs(a), fabs(b)));
}

/* Less than 0, 0 or more. Numbers come before texts, and FALSE and TRUE
 * last. An empty cell is like the other one. */
static double compare_values(const struct value *a, const struct value *b)
{
    enum kind left = a->kind == EMPTY ? b->kind : a->kind;
    enum kind right = b->kind == EMPTY ? left : b->kind;
    if (left != right)
        return left == NUMBER || right == LOGICAL ? -1 : 1;
    if (left == TEXT)
        return compare(a->kind == EMPTY ? "" : a->text,
                       b->kind == EMPTY ? "" : b->text);
    return plus(a->number, -b->number);
}

/* As it is shown in a text. */
static const char *as_text(const struct value *v, char buffer[NUMBER_TEXT])
{
    *buffer = '\0';
    if (v->kind == NUMBER)
        write_number(buffer, v->number, MOST_DIGITS);
    return v->kind == TEXT ? v->text :
           v->kind == LOGICAL ? truths[v->number != 0] : buffer;
}

static void join(struct work *w, struct value *a, const struct value *b)
{
    char first[NUMBER_TEXT], second[NUMBER_TEXT];
    const char *s = as_text(a, first), *t = as_text(b, second);
    int n = (int)strlen(s), m = (int)strlen(t) + 1;
    /* If the first one was put together just before, the other one only comes
     * behind it. */
    char *to = w->texts + w->used;
    if (s >= w->texts && s + n + 1 == to)
        to -= n + 1;
    if (n + m > RESULT_SIZE || to + n + m > w->texts + sizeof(w->texts)) {
        set_mistake(a, NO_RESULT);
        return;
    }
    memmove(to, s, (size_t)n);
    memcpy(to + n, t, (size_t)m);
    w->used = (int)(to - w->texts) + n + m;
    a->kind = TEXT;
    a->text = to;
}

/* The last two values become one. */
static void calculate(const struct sheet *s, struct work *w, int sign)
{
    struct value *b = &w->values[--w->count], *a = b - 1;
    if (sign >= T_PLUS) {
        make_number(s, a);
        make_number(s, b);
    } else {
        make_single(s, a);
        make_single(s, b);
    }
    if (a->kind == MISTAKE)
        return;
    if (b->kind == MISTAKE) {
        *a = *b;
        return;
    }
    if (sign == T_JOIN) {
        join(w, a, b);
        return;
    }
    if (sign < T_JOIN) {
        double order = compare_values(a, b);
        int less = sign == T_BELOW || sign == T_NOT_ABOVE;
        int more = sign == T_ABOVE || sign == T_NOT_BELOW;
        set_truth(a, order == 0 ? sign == T_EQUAL || sign == T_NOT_ABOVE ||
                                  sign == T_NOT_BELOW
                                : sign == T_UNEQUAL ||
                                  (order < 0 ? less : more));
        return;
    }
    double x = a->number, y = b->number;
    if (sign == T_DIVIDE && y == 0)
        set_mistake(a, DIVIDED_BY_0);
    else if (sign == T_POWER && x == 0 && y <= 0)
        set_mistake(a, y == 0 ? NO_RESULT : DIVIDED_BY_0);
    else
        set_number(a, sign == T_PLUS ? plus(x, y) :
                      sign == T_MINUS ? plus(x, -y) :
                      sign == T_TIMES ? x * y :
                      sign == T_DIVIDE ? x / y : pow(x, y));
}

static int strength(int sign)
{
    return sign < T_JOIN ? 1 : sign == T_JOIN ? 2 : sign < T_TIMES ? 3 :
           sign < T_POWER ? 4 : 5;
}

/* Do what is waiting in this bracket, but only what is as strong as this. */
static void catch_up(const struct sheet *s, struct work *w, int least)
{
    while (w->waiting > w->brackets[w->depth].signs &&
           strength(w->signs[w->waiting - 1]) >= least)
        calculate(s, w, w->signs[--w->waiting]);
}

static void open_up(struct work *w, int function)
{
    struct bracket *b = &w->brackets[++w->depth];
    memset(b, 0, sizeof(*b));
    b->function = (unsigned char)function;
    b->minus = (unsigned char)w->minus;
    b->signs = (unsigned char)w->waiting;
    b->first = (short)w->count;
    w->minus = 0;
}

static int is_logical(const struct bracket *b)
{
    return b->function == AND || b->function == OR;
}

/* One more for SUM and the like. */
static void gather(struct bracket *b, double x)
{
    int function = b->function, is_first = b->count++ == 0;
    if (is_logical(b))
        x = x != 0;
    if (function == SUM || function == AVERAGE) {
        b->sum += x;
        b->all += fabs(x);
    } else if (function == PRODUCT) {
        b->sum = is_first ? x : b->sum * x;
    } else if (is_first || (function == MIN || function == AND ? x < b->best
                                                              : x > b->best)) {
        b->best = x;
    }
}

int sheet_sum(const struct sheet *s, const struct area *a, struct cell *sum)
{
    struct bracket b = { .function = SUM };
    int row = a->top, column = a->left, percents = 0;
    const struct cell *c;
    for (; (c = sheet_next(s, a, &row, &column)); column++) {
        int look = c->look & NUMBER_LOOK;
        if (c->shows != NUMBER && c->shows != PERCENT)
            continue;
        gather(&b, c->number);
        percents += look ? look == PERCENTS : c->shows == PERCENT;
    }
    *sum = (struct cell){ .number = without_rest((double)b.sum, b.all),
                          .shows = percents == b.count ? PERCENT : NUMBER };
    return b.count;
}

static void note_mistake(struct bracket *b, double which)
{
    if (!b->mistake && b->function != COUNT)
        b->mistake = (int)which + 1;
}

/* The value of an argument is complete. 0 if there wasn't enough time for all
 * of a large area: there, only numbers count, but for AND and OR also what is
 * TRUE or FALSE. */
static int use_argument(const struct sheet *s, struct work *w, int *steps)
{
    struct bracket *b = &w->brackets[w->depth];
    struct value *v = &w->values[w->count - 1];
    const struct cell *c;
    if (b->function > OR && b->function != UNKNOWN)
        return 1;
    if (b->function <= OR && v->kind == FORMULA) {
        struct area a = { v->top, v->left, v->bottom, v->right };
        if (w->row < 0) {
            w->row = a.top;
            w->column = a.left;
        }
        for (int before = w->row;
             (c = sheet_next(s, &a, &w->row, &w->column)); before = w->row) {
            if (c->shows == NUMBER || c->shows == PERCENT ||
                (c->shows == LOGICAL && is_logical(b)))
                gather(b, c->number);
            else if (c->shows == MISTAKE)
                note_mistake(b, c->number);
            w->column++;
            *steps -= 1 + w->row - before;
            if (*steps <= 0)
                return 0;
        }
        w->row = -1;
    } else if (b->function <= OR && v->kind != EMPTY) {
        if (make_number(s, v))
            gather(b, v->number);
        else
            note_mistake(b, v->number);
    }
    w->count--;
    return 1;
}

/* What SUM and the like have gathered. */
static void sum_up(const struct bracket *b, struct value *v)
{
    int function = b->function;
    double sum = (double)b->sum;
    if (b->mistake)
        set_mistake(v, b->mistake - 1);
    else if (is_logical(b))
        b->count ? set_truth(v, b->best != 0) : set_mistake(v, WRONG_KIND);
    else if (function == AVERAGE && !b->count)
        set_mistake(v, DIVIDED_BY_0);
    else
        set_number(v, function == COUNT ? b->count :
                      function == PRODUCT ? sum :
                      function == MIN || function == MAX ? b->best :
                      without_rest(sum, b->all) /
                      (function == AVERAGE ? b->count : 1));
}

/* The bracket is closed: the first of its n arguments becomes the value. */
static void call(const struct sheet *s, const struct bracket *b,
                 struct value *v, int n)
{
    if (b->function == GROUP)
        return;
    if (b->function <= OR) {
        sum_up(b, v);
        return;
    }
    for (int i = 0; i < n && (i == 0 || b->function != IF); i++) {
        if (!make_number(s, &v[i])) {
            *v = v[i];
            return;
        }
    }
    double x = v->number, y = v[1].number;
    switch (b->function) {
    case IF:
        if (x != 0 || n > 2)
            *v = v[x != 0 ? 1 : 2];
        else
            set_truth(v, 0);
        make_single(s, v);
        return;
    case NOT:
        set_truth(v, x == 0);
        return;
    case ROUND:
        x = round_to(x, y < -400 ? -400 : y > 400 ? 400 : (int)y);
        break;
    case MOD:
        if (y == 0) {
            set_mistake(v, DIVIDED_BY_0);
            return;
        }
        x = fabs(x / y) < 1e15 ? plus(x, -y * floor(x / y)) : NAN;
        break;
    case INT:       x = floor(x); break;
    case ABS:       x = fabs(x); break;
    case SQRT:      x = x < 0 ? NAN : sqrt(x); break;
    case PI:        x = M_PI; break;
    case EXP:       x = exp(x); break;
    case LN:        x = x <= 0 ? NAN : log(x); break;
    case LOG10:     x = x <= 0 ? NAN : log10(x); break;
    case SIN:       x = sin(x); break;
    case COS:       x = cos(x); break;
    case TAN:       x = tan(x); break;
    default:
        set_mistake(v, NO_NAME);
        return;
    }
    set_number(v, x);
}

static void begin_work(struct work *w)
{
    w->at = w->minus = w->count = w->waiting = w->depth = w->used = 0;
    w->row = -1;
    w->brackets[0] = (struct bracket){ .function = GROUP };
}

/* Go through the tokens. 0 if that isn't done yet, and else the result is the
 * first value. */
static int work_on(const struct sheet *s, struct work *w,
                   const unsigned char *tokens, int *steps)
{
    while (*steps > 0) {
        const unsigned char *t = tokens + w->at;
        struct bracket *b = &w->brackets[w->depth];
        struct value *v = &w->values[w->count];
        struct area a;
        int is_there = 1;               /* a new value */
        --*steps;
        switch (*t) {
        case T_NUMBER:
            v->kind = NUMBER;
            memcpy(&v->number, t + 1, sizeof(v->number));
            break;
        case T_TEXT:
            v->kind = TEXT;
            v->text = (const char *)t + 2;
            break;
        case T_FALSE:
        case T_TRUE:
            set_truth(v, *t == T_TRUE);
            break;
        case T_CELL:
        case T_RANGE:
            a = area_at(t);
            v->kind = FORMULA;
            v->top = (short)a.top;
            v->bottom = (short)a.bottom;
            v->left = (unsigned char)a.left;
            v->right = (unsigned char)a.right;
            break;
        case T_LOST_CELL:
        case T_LOST_RANGE:
            set_mistake(v, GONE);
            break;
        case T_NAME:            /* or is it a function? */
            set_mistake(v, NO_NAME);
            is_there = t[token_size(t)] != T_FUNCTION + UNKNOWN;
            break;
        case T_MINUS_SIGN:
            w->minus = w->minus == 1 ? 2 : 1;
            is_there = 0;
            break;
        case T_PLUS_SIGN:
            is_there = 0;
            break;
        case T_PERCENT:
            v = &w->values[--w->count];
            if (make_number(s, v))
                v->number /= 100;
            break;
        case T_COMMA:
        case T_SEMICOLON:
        case T_CLOSE:
        case T_END:
            catch_up(s, w, 1);
            if (*t == T_END)
                return 1;
            /* PI() has no argument. */
            if (w->count > b->first && !use_argument(s, w, steps))
                return 0;
            is_there = *t == T_CLOSE;
            if (!is_there)
                break;
            v = &w->values[b->first];
            call(s, b, v, w->count - b->first);
            w->count = b->first;
            w->minus = b->minus;
            w->depth--;
            break;
        case T_OPEN:
            open_up(w, GROUP);
            is_there = 0;
            break;
        default:
            is_there = 0;
            if (*t >= T_FUNCTION) {
                open_up(w, *t - T_FUNCTION);
                break;
            }
            catch_up(s, w, strength(*t));
            w->signs[w->waiting++] = *t;
        }
        if (is_there) {
            if (w->minus && make_number(s, v))
                set_number(v, w->minus == 1 ? -v->number : v->number);
            w->minus = 0;
            w->count++;
        }
        w->at += token_size(t);
    }
    return 0;
}

/* The cell has its value. */
static void store(struct sheet *s, struct cell *c, struct value *v)
{
    struct formula *f = c->formula;
    char *text = 0;
    f->state = READY;
    s->now = f->up;
    make_single(s, v);
    if (v->kind == EMPTY)
        set_number(v, 0);
    if (v->kind == TEXT) {
        if (c->shows == TEXT && strcmp(cell_string(c), v->text) == 0)
            return;
        text = sheet_text(s, v->text);
        set_mistake(v, NO_ROOM);        /* if there is no memory for it */
    }
    s->news |= text || c->shows != v->kind || c->number != v->number;
    lose_text(s, f);
    f->text = text;
    c->shows = text ? TEXT : (unsigned char)v->kind;
    c->number = v->number;
}

static void start(struct sheet *s, struct cell *c, struct cell *up)
{
    struct formula *f = c->formula;
    f->round = s->round;
    f->state = LOOKING;
    f->up = up;
    f->at = 0;
    f->row = -1;
    s->now = c;
}

/* Is all there that this formula needs? If not, it is the other one's turn. */
static void look_around(struct sheet *s, struct cell *c, int *steps)
{
    struct formula *f = c->formula;
    for (; f->tokens[f->at]; f->at = (unsigned char)(f->at +
                                     token_size(&f->tokens[f->at]))) {
        const unsigned char *t = &f->tokens[f->at];
        struct cell *other;
        if (*t != T_CELL && *t != T_RANGE)
            continue;
        struct area a = area_at(t);
        int row = f->row < 0 ? a.top : f->row, before = row;
        int column = f->row < 0 ? a.left : f->column;
        for (; (other = sheet_next(s, &a, &row, &column)); column++) {
            struct formula *g = other->formula;
            f->row = (short)row;
            f->column = (short)column;
            if (*steps <= 0)
                return;
            *steps -= 1 + row - before;
            before = row;
            if (other->kind != FORMULA)
                continue;
            if (g->round != s->round) {
                start(s, other, c);
                return;
            }
            /* All that need a circle are as wrong as those in it. */
            if (g->state != READY ||
                (other->shows == MISTAKE && other->number == LOOP)) {
                set_mistake(s->work->values, LOOP);
                store(s, c, s->work->values);
                return;
            }
        }
        f->row = -1;
    }
    f->state = WORKING;
    begin_work(s->work);
}

void sheet_restart(struct sheet *s)
{
    s->round++;
    s->now = 0;
    s->row = s->index = 0;
}

int sheet_calculate(struct sheet *s, int steps)
{
    while (steps > 0) {
        struct cell *c = s->now;
        if (c && c->formula->state == LOOKING) {
            look_around(s, c, &steps);
        } else if (c) {
            if (work_on(s, s->work, c->formula->tokens, &steps))
                store(s, c, s->work->values);
        } else if (sheet_is_right(s)) {
            return 1;
        } else if (s->index >= s->rows[s->row].count) {
            s->index = 0;
            s->row++;
            steps--;
        } else {
            c = &s->rows[s->row].cells[s->index++];
            steps--;
            if (c->kind == FORMULA && c->formula->round != s->round)
                start(s, c, 0);
        }
    }
    return sheet_is_right(s);
}
