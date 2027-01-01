#include "inside.h"

/* The functions, and all statements that take a while, except for pictures
 * and sound. */

/* ---- results ------------------------------------------------------------ */

static int give_number(struct basic *b, const struct step *s, double v)
{
    if (!set_number(&b->numbers[s->c], v))
        stop(b, TOO_BIG, "the result is too big.");
    return 5;
}

static int give_whole(struct basic *b, const struct step *s, int i)
{
    set_whole(&b->numbers[s->c], i);
    return 1;
}

static struct text *top_text(const struct basic *b)
{
    return b->stack[b->top - 1];
}

static void push_text(struct basic *b, struct text *t)
{
    b->stack[b->top++] = t;
}

static void drop_text(struct basic *b)
{
    release_text(b, b->stack[--b->top]);
}

/* This text takes the place of the last one on the stack. */
static int change_top(struct basic *b, struct text *new)
{
    struct text **top = &b->stack[b->top - 1];
    int cost = (bytes_of(*top) + bytes_of(new)) / 16;
    release_text(b, *top);
    *top = new;
    return cost + 3;
}

/* ---- numbers ------------------------------------------------------------ */

void shuffle(struct basic *b)
{
    unsigned low, high;
    __asm__ volatile ("rdtsc" : "=a"(low), "=d"(high));
    b->chance += (unsigned long long)high << 32 | low;
}

/* 64 bits by chance ("splitmix"). */
static unsigned long long chance(struct basic *b)
{
    unsigned long long x = b->chance += 0x9E3779B97F4A7C15u;
    x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9u;
    x = (x ^ x >> 27) * 0x94D049BB133111EBu;
    return x ^ x >> 31;
}

/* RND: from 0 up to 1; with a number, a whole one from 1 to that. */
static int random(struct basic *b, const struct step *s)
{
    int most = whole_part(&b->numbers[s->a]);
    unsigned long long x = chance(b);
    union number n;
    if (s->x && most > 0 && most < 0x7FFFFFFF)
        return give_whole(b, s, (int)((x >> 32) * (unsigned)most >> 32) + 1);
    /* The bits of a number from 1 up to 2. */
    n.w.tag = 0x3FF00000u | (unsigned)(x >> 44);
    n.w.i = (int)(x >> 12);
    if (!s->x || most <= 0)
        return give_number(b, s, n.d - 1);
    return give_number(b, s, floor((n.d - 1) * value_of(&b->numbers[s->a])) +
                             1);
}

static int randomize(struct basic *b, const struct step *s)
{
    const union number *n = &b->numbers[s->a];
    if (s->x)
        b->chance = (unsigned long long)n->w.tag << 32 | (unsigned)n->w.i;
    else
        shuffle(b);
    return 1;
}

/* What is 5 in the next digit is rounded up, also if it is a tiny bit less
 * because a double can't say it exactly: 2.675 gives 2.68. */
static double round_to(double v, int digits)
{
    long double unit = 1, scaled;
    if (digits > 15 || digits < -300)
        return digits > 0 ? v : 0;
    for (int i = digits < 0 ? -digits : digits; i; i--)
        unit *= 10;
    scaled = digits < 0 ? fabs(v) / unit : fabs(v) * unit;
    if (scaled >= 1e15)
        return v;
    scaled = floor((double)(scaled + 0.5L + scaled * 1e-15L));
    scaled = digits < 0 ? scaled * unit : scaled / unit;
    return (double)(v < 0 ? -scaled : scaled);
}

static int no_value(struct basic *b, const char *name, const union number *n)
{
    char text[NUMBER_TEXT];
    number_text(text, n);
    return stop(b, BAD_VALUE, "%s(%s) has no result.", name, text);
}

static int calculate(struct basic *b, const struct step *s)
{
    const union number *n = &b->numbers[s->a], *o = &b->numbers[s->b];
    union number *to = &b->numbers[s->c];
    double x = value_of(n), y = value_of(o);
    int digits;
    switch (s->op) {
    case DO_ABS:   give_number(b, s, fabs(x)); break;
    case DO_SGN:   give_whole(b, s, (x > 0) - (x < 0)); break;
    case DO_INT:
    case DO_FIX:
        /* What isn't kept as a whole number has a fraction, or is larger
         * than an int. */
        if (is_whole(n))
            copy_number(to, n);
        else if (fabs(x) >= 2147483647)
            give_number(b, s, s->op == DO_FIX && x < 0 ? ceil(x) : floor(x));
        else
            give_whole(b, s, whole_part(n) + (s->op == DO_FIX && x < 0));
        break;
    case DO_MIN:   copy_number(to, x < y ? n : o); break;
    case DO_MAX:   copy_number(to, x > y ? n : o); break;
    case DO_ROUND:
        digits = whole_part(o);
        give_number(b, s, round_to(x, digits));
        return 5 - max(min(digits, 0), -300) / 3;
    case DO_SQR:
        if (x < 0)
            return no_value(b, "SQR", n);
        give_number(b, s, sqrt(x));
        break;
    case DO_LOG:
        if (x <= 0)
            return no_value(b, "LOG", n);
        give_number(b, s, log(x));
        break;
    case DO_EXP:   give_number(b, s, exp(x)); break;
    case DO_SIN:   give_number(b, s, sin(x)); break;
    case DO_COS:   give_number(b, s, cos(x)); break;
    case DO_TAN:   give_number(b, s, tan(x)); break;
    case DO_ATN:   give_number(b, s, atan(x)); break;
    case DO_ATN2:  give_number(b, s, atan2(x, y)); break;
    }
    return s->op >= DO_SQR && s->op <= DO_LOG ? 30 : 5;
}

/* ---- texts -------------------------------------------------------------- */

static int too_long(struct basic *b)
{
    return stop(b, TOO_LONG, "a text can't have more than %d bytes.",
                TEXT_MOST);
}

/* So many characters of the last text, from this one on, counted from 0. */
static int part_of_top(struct basic *b, int first, int count)
{
    struct text *t = top_text(b), *new = 0;
    int all = chars_of(t);
    if (first <= 0 && count >= all)
        return 1;
    if (count > 0 && first < all) {
        int from = byte_of_char(t, first);
        int to = byte_of_char(t, first + min(count, all - first));
        new = text_of(b, t->s + from, to - from);
    }
    return change_top(b, new);
}

static int middle(struct basic *b, const struct step *s)
{
    int from = whole_part(&b->numbers[s->a]);
    if (from < 1)
        return stop(b, BAD_VALUE, "MID$ counts the letters from 1, not from "
                                  "%d.", from);
    return part_of_top(b, from - 1, whole_part(&b->numbers[s->b]));
}

static int character(struct basic *b, const struct step *s)
{
    int c = whole_part(&b->numbers[s->a]);
    char text[8];
    if (c < 0 || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        return stop(b, BAD_VALUE, "CHR$(%d) isn't a letter.", c);
    push_text(b, text_of(b, text, utf8_put((uint32_t)c, text)));
    return 3;
}

static int code_of(struct basic *b, const struct step *s)
{
    const struct text *t = top_text(b);
    uint32_t c = 0;
    if (t && !utf8_get(t->s, (uint32_t)t->bytes, &c))
        c = (unsigned char)t->s[0];
    drop_text(b);
    return give_whole(b, s, (int)c);
}

static int text_of_number(struct basic *b, const struct step *s)
{
    char text[NUMBER_TEXT];
    number_text(text, &b->numbers[s->a]);
    push_text(b, text_of(b, text, (int)strlen(text)));
    return text_cost(&b->numbers[s->a]);
}

static int value_of_text(struct basic *b, const struct step *s)
{
    const char *text = chars_in(top_text(b)), *end;
    if (!read_number(text, &end, &b->numbers[s->c]))
        stop(b, TOO_BIG, "the number in this text is too big.");
    int cost = reading_cost(text, (int)(end - text));
    drop_text(b);
    return cost;
}

/* UPPER$ and LOWER$. This can take long as well: utf8_capital looks for each
 * letter outside of ASCII in a table. */
static int change_case(struct basic *b, int up)
{
    struct text *t = top_text(b);
    int at = b->done, cost = 5;
    if (!t)
        return 1;
    if (!at) {                  /* a copy that nobody else uses */
        struct text *new = new_text(b, t->bytes);
        if (!new)
            return 0;
        memcpy(new->s, t->s, (size_t)t->bytes);
        new->chars = t->chars;
        cost += change_top(b, new);
        t = new;
    }
    for (int n; at < t->bytes && cost < 5000; at += n) {
        char *c = t->s + at, other[4];
        uint32_t code;
        n = 1;
        if (up && *c >= 'a' && *c <= 'z') {
            *c = (char)(*c - 'a' + 'A');
        } else if (!up && !(*c & 0x80)) {
            *c = lower(*c);
        } else if (*c & 0x80) {
            n = utf8_get(c, (uint32_t)(t->bytes - at), &code);
            code = !n ? 0 : up ? utf8_capital(code) : utf8_small(code);
            if (n && utf8_put(code, other) == n)
                memcpy(c, other, (size_t)n);
            n = max(n, 1);
            cost += 5;
        }
    }
    b->again = at < t->bytes;
    b->done = b->again ? at : 0;
    return cost;
}

/* STRING$: so many times the text on the stack. */
static int repeat(struct basic *b, int count)
{
    const struct text *t = top_text(b);
    struct text *new = 0;
    if (t && count > 0) {
        if (count > TEXT_MOST / t->bytes)
            return too_long(b);
        new = new_text(b, count * t->bytes);
        if (!new)
            return 0;
        /* The first one, and then all that is there already. */
        memcpy(new->s, t->s, (size_t)t->bytes);
        for (int i = t->bytes; i < new->bytes; i *= 2)
            memcpy(new->s + i, new->s, (size_t)min(i, new->bytes - i));
        new->chars = count * t->chars;
    }
    return change_top(b, new);
}

static int join(struct basic *b)
{
    struct text *second = top_text(b), *first = b->stack[b->top - 2], *new;
    if (first && second) {
        if (first->bytes + second->bytes > TEXT_MOST)
            return too_long(b);
        new = new_text(b, first->bytes + second->bytes);
        if (!new)
            return 0;
        memcpy(new->s, first->s, (size_t)first->bytes);
        memcpy(new->s + first->bytes, second->s, (size_t)second->bytes);
        new->chars = first->chars + second->chars;
    } else {
        new = hold(first ? first : second);
    }
    drop_text(b);
    return change_top(b, new);
}

/* By the numbers of the letters: UTF-8 has the same order. */
static int compare(struct basic *b, const struct step *s)
{
    const struct text *second = top_text(b), *first = b->stack[b->top - 2];
    int n = min(bytes_of(first), bytes_of(second)), is;
    int order = memcmp(chars_in(first), chars_in(second), (size_t)n);
    if (!order)
        order = bytes_of(first) - bytes_of(second);
    switch (s->x) {
    case DO_EQUAL:     is = order == 0; break;
    case DO_NOT_EQUAL: is = order != 0; break;
    case DO_LESS:      is = order < 0; break;
    case DO_NOT_LESS:  is = order >= 0; break;
    case DO_MORE_THAN: is = order > 0; break;
    default:           is = order <= 0;
    }
    drop_text(b);
    drop_text(b);
    give_whole(b, s, -is);
    return 2 + n / 16;
}

/* This can take long, so it is done in parts: b->done says where it goes on.
 * All else is as it was. */
static int search(struct basic *b, const struct step *s)
{
    const struct text *what = top_text(b), *in = b->stack[b->top - 2];
    int from = whole_part(&b->numbers[s->a]), at = b->done, found = 0;
    int length = bytes_of(what), last = bytes_of(in) - length, tried = 0;
    if (from < 1)
        return stop(b, BAD_VALUE, "INSTR counts the letters from 1, not from "
                                  "%d.", from);
    if (!at)
        at = byte_of_char(in, from - 1);

    b->done = 0;
    for (; at <= last && from <= chars_of(in); at++) {
        int n = 0;
        if (tried > 20000) {
            b->done = at;
            b->again = 1;
            return tried / 8;
        }
        while (n < length && in->s[at + n] == what->s[n])
            n++;
        tried += n + 1;
        if (n == length) {
            /* Which character is it? */
            found = at + 1;
            for (int i = 0; i < at && in->bytes != in->chars; i++)
                found -= !is_first_byte(in->s[i]);
            break;
        }
    }
    drop_text(b);
    drop_text(b);
    give_whole(b, s, found);
    return 5 + tried / 8 + at / 16;
}

static void two_digits(char *to, int v)
{
    to[0] = (char)('0' + v / 10 % 10);
    to[1] = (char)('0' + v % 10);
}

static int date_or_time(struct basic *b, int date)
{
    struct basic_time t;
    char text[] = "00:00:00", day[] = "2000-00-00";
    memset(&t, 0, sizeof(t));
    b->host.now(b->host.data, &t);
    if (date) {
        two_digits(day, t.year / 100);
        two_digits(day + 2, t.year);
        two_digits(day + 5, t.month);
        two_digits(day + 8, t.day);
        push_text(b, text_of(b, day, 10));
    } else {
        two_digits(text, t.hour);
        two_digits(text + 3, t.minute);
        two_digits(text + 6, t.second);
        push_text(b, text_of(b, text, 8));
    }
    return 100;
}

static int inkey(struct basic *b)
{
    static const char *const names[] = {
        "UP", "DOWN", "RIGHT", "LEFT", "HOME", "END", "DELETE", "PAGEUP",
        "PAGEDOWN"
    };
    int key = b->host.key(b->host.data), n;
    char text[8];
    const char *name = text;
    if (key >= BASIC_UP && key <= BASIC_PAGE_DOWN) {
        name = names[key - BASIC_UP];
    } else if (key == '\n' || key == '\r') {
        name = "ENTER";
    } else if (key == 27) {
        name = "ESC";
    } else if (key == '\t') {
        name = "TAB";
    } else if (key == '\b' || key == 127) {
        name = "BACKSPACE";
    } else {
        n = key > 0 && key < BASIC_UP ? utf8_put((uint32_t)key, text) : 0;
        text[n] = '\0';
    }
    push_text(b, text_of(b, name, (int)strlen(name)));
    /* If there is none, others can have their turn. */
    return *name ? 10 : OTHERS_TURN;
}

/* ---- PRINT -------------------------------------------------------------- */

/* All of these write into the file f, or on the screen if that is null. */

/* How many letters fit into a row. */
static int cols_of(const struct basic *b, const struct file *f)
{
    int cols = f ? 0 : b->host.cols(b->host.data);
    return cols ? cols : 0x7FFFFFFF;
}

/* Where PRINT goes on. */
static int *column_of(struct basic *b, struct file *f)
{
    return f ? &f->column : &b->column;
}

static int print(struct basic *b, struct file *f, const char *s, int n)
{
    int cols = cols_of(b, f), *column = column_of(b, f);
    for (int i = 0; i < n; i++) {
        int letter = (unsigned char)s[i] >= ' ' && s[i] != 0x7F &&
                     is_first_byte(s[i]);
        if (s[i] == '\n' || (letter && *column == cols))
            *column = 0;
        *column += letter;
    }
    if (f)
        add_to_file(b, f, s, n);
    else if (n)
        b->host.print(b->host.data, s, n);
    return 10 + n / 4;
}

static void say(struct basic *b, const char *s)
{
    print(b, 0, s, (int)strlen(s));
}

static int print_spaces(struct basic *b, struct file *f, int count)
{
    static const char spaces[] = "                                ";
    int cost = 0;
    for (count = min(count, TEXT_MOST); count > 0; count -= 32)
        cost += print(b, f, spaces, min(count, 32));
    return cost;
}

/* To the next column of 16. If that doesn't begin in this row, it is the first
 * one of the next. */
static int next_column(struct basic *b, struct file *f)
{
    int column = *column_of(b, f), next = column / 16 * 16 + 16;
    return print_spaces(b, f, min(next, cols_of(b, f)) - column);
}

/* Whatever is there already stays. */
static int go_to_column(struct basic *b, struct file *f, int column)
{
    int now = *column_of(b, f);
    if (now == cols_of(b, f))
        now = 0;
    return print_spaces(b, f, max(column, 1) - 1 - now);
}

static int do_print(struct basic *b, const struct step *s)
{
    struct file *f = s->b ? file_to_write(b, s->b) : 0;
    const union number *n = &b->numbers[s->a];
    const struct text *t;
    char text[NUMBER_TEXT];
    int cost;
    if (s->b && !f)
        return 0;
    if (f && !s->x)
        begin_with(f);
    switch (s->op) {
    case DO_PRINT_NUMBER:
        number_text(text, n);
        print(b, f, text, (int)strlen(text));
        cost = 10 + text_cost(n);
        break;
    case DO_PRINT_TEXT:
        t = b->stack[b->top - s->a];
        cost = print(b, f, chars_in(t), bytes_of(t));
        drop_texts(b, b->top - s->c);
        break;
    case DO_PRINT_COMMA: cost = next_column(b, f); break;
    case DO_PRINT_TAB:   cost = go_to_column(b, f, whole_part(n)); break;
    default:             cost = print(b, f, "\n", 1);
    }
    if (f && b->state == BASIC_MISTAKE)
        undo(f);
    return cost;
}

/* ---- INPUT -------------------------------------------------------------- */

/* Ask once more, if that is so. */
static int ask(struct basic *b)
{
    const struct step *s = &b->code[b->asks];
    const struct text *question = b->texts[s->a];
    const char *text = chars_in(question);
    char last = question ? text[question->bytes - 1] : '\0';
    print(b, 0, text, bytes_of(question));
    /* "Your name? " says all, but "YOUR NAME" doesn't. */
    if (s->x && last != ' ')
        say(b, last && strchr("?:!.>=", last) ? " " : "? ");
    give_memory(b, b->answer);
    b->answer = 0;
    b->answer_at = 0;
    b->state = BASIC_ASKS;
    return PAUSED;
}

/* The next part of the line, up to a comma, or for a text at the end what `all`
 * says: see DO_INPUT_TEXT. Returns where it is, its length, and whether there
 * was a comma. */
static const char *next_part(struct basic *b, int all, int *length,
                             int *comma)
{
    const char *line = b->answer ? b->answer : "", *from, *to;
    from = line + b->answer_at;
    while (all != WHOLE_LINE && (*from == ' ' || *from == '\t'))
        from++;
    if (all) {
        to = from + strlen(from);
    } else if (*from == '"') {
        for (to = ++from; *to && *to != '"'; to++)
            ;
    } else {
        for (to = from; *to && *to != ','; to++)
            ;
    }
    *length = (int)(to - from);
    while (!all && *to && *to != ',')
        to++;
    *comma = *to == ',';
    b->answer_at = (int)(to - line) + *comma;
    return from;
}

void basic_answer(struct basic *b, const char *line, int n)
{
    if (b->state != BASIC_ASKS)
        return;
    const struct step *s = &b->code[b->asks];
    union number number;
    int length, comma;
    b->state = BASIC_RUNS;
    b->column = 0;
    b->step = b->asks;          /* for a mistake */
    n = min(n, TEXT_MOST);
    if (!line) {
        stop(b, NO_MORE, "there is no more to read for this INPUT.");
        if (b->no_answers++)    /* RESUME would ask again and again */
            b->handler.w.i = 0;
    } else if (!(b->answer = take_memory(b, (size_t)n + 1))) {
        memory_is_full(b);
    }
    if (b->state == BASIC_MISTAKE) {
        go_on(b);
        return;
    }
    memcpy(b->answer, line, (size_t)n);
    b->answer[n] = '\0';

    const char *wrong = 0;
    for (int i = 0; i < s->b && !wrong; i++) {
        int is_text = s->c >> i & 1, is_last = i == s->b - 1;
        const char *from = next_part(b, is_text && is_last, &length, &comma);
        if (!is_text && !is_number(from, length, &number))
            wrong = "This isn't a number. Please try again.\n";
        else if (comma == is_last)
            wrong = "";         /* too much, or not enough */
    }
    b->answer_at = 0;
    b->step = b->asks + 1;
    if (!wrong)
        return;
    if (*wrong) {
        say(b, wrong);
    } else {
        char text[NUMBER_TEXT];
        set_whole(&number, s->b);
        number_text(text, &number);
        say(b, "Please type ");
        say(b, text);
        say(b, s->b == 1 ? " number.\n" :
                   " values, with a comma between them.\n");
    }
    ask(b);
}

/* ---- DIM, READ ---------------------------------------------------------- */

static void forget_array(struct basic *b, struct array *a)
{
    if (a->data && a->is_text)
        for (int i = 0; i < a->count; i++)
            release_text(b, ((struct text **)a->data)[i]);
    give_memory(b, a->data);
    a->data = 0;
    a->count = 0;
    memset(a->size, 0, sizeof(a->size));
}

static int dim(struct basic *b, const struct step *s)
{
    struct array *a = &b->arrays[s->a];
    int at[3] = { s->b, 0, 0 };
    unsigned size[3] = { 0, 0, 0 };
    size_t each = a->is_text ? sizeof(struct text *) : sizeof(union number);
    size_t others = 0;          /* what all else needs */
    double count = 1;
    char text[NUMBER_TEXT];
    if (s->x > 1) {
        at[1] = s[1].a;
        at[2] = s[1].b;
    }
    for (int i = 0; i < s->x; i++) {
        int most = whole_part(&b->numbers[at[i]]);
        if (most < 0) {
            number_text(text, &b->numbers[at[i]]);
            return stop(b, OUTSIDE, "%s can't be the largest index of an "
                                    "array.", text);
        }
        size[i] = (unsigned)most + 1;
        count *= size[i];
    }

    /* A second DIM makes a new array. The old one only goes first if there
     * isn't enough memory for both, and if that can help. How much memory the
     * texts in it have, nobody knows. */
    if (!a->is_text)
        others = b->used - (size_t)a->count * each;
    int fits = count * (double)each + (double)others <=
               min(b->host.memory, 0x7FFFFFF);
    void *data = fits ? take_memory(b, (size_t)count * each) : 0;
    if (fits)
        forget_array(b, a);
    if (fits && !data)
        data = take_memory(b, (size_t)count * each);
    if (!data)
        return stop(b, NO_MEMORY, "there isn't enough memory for the array "
                                  "%s.", b->names + a->name);
    a->data = data;
    a->count = (int)count;
    memcpy(a->size, size, sizeof(size));
    for (int i = 0; i < a->count; i++) {
        if (a->is_text)
            ((struct text **)a->data)[i] = 0;
        else
            set_whole((union number *)a->data + i, 0);
    }
    return 10 + a->count / 8;
}

static const char *next_data(struct basic *b)
{
    if (b->item < b->item_count)
        return b->data + b->items[b->item++];
    stop(b, NO_DATA, "there is no more DATA to READ.");
    return 0;
}

static int read_data(struct basic *b, const struct step *s)
{
    if (!s->x)
        set_whole(&b->numbers[s->b], b->item);
    const char *item = next_data(b);
    union number *to = &b->numbers[s->c];
    char text[40];
    if (!item)
        return 0;
    int length = (int)strlen(item), cost = 10 + length / 8;
    if (s->op == DO_READ_NUMBER)
        cost += reading_cost(item, length);
    if (s->op == DO_READ_TEXT) {
        push_text(b, length > TEXT_MOST ? 0 : text_of(b, item, length));
        if (length > TEXT_MOST)
            too_long(b);
    } else if (!length) {
        set_whole(to, 0);
    } else if (!is_number(item, length, to)) {
        snprintf(text, sizeof(text), "%s", item);
        stop(b, WRONG_TYPE, "this READ needs a number, but the DATA is %s.",
             text);
    }
    return cost;
}

/* ---- all of them -------------------------------------------------------- */

int do_function(struct basic *b, const struct step *s)
{
    const union number *n = &b->numbers[s->a];
    const char *part;
    int count, comma;
    switch (s->op) {
    case DO_JOIN:         return join(b);
    case DO_COMPARE:      return compare(b, s);
    case DO_END:                /* what is still open is saved first */
        if (close_next(b, 1)) {
            b->again = 1;
            return OTHERS_TURN;
        }
        if (b->state != BASIC_MISTAKE)
            b->state = BASIC_ENDED;
        return PAUSED;
    case DO_DIM:          return dim(b, s);
    case DO_READ_NUMBER:
    case DO_READ_TEXT:    return read_data(b, s);
    case DO_RESTORE:
        b->item = s->a;
        if (b->mistake.moved == &b->item)       /* RESUME begins there */
            b->mistake.moved = 0;
        return 1;

    case DO_PRINT_NUMBER:
    case DO_PRINT_TEXT:
    case DO_PRINT_LINE:
    case DO_PRINT_COMMA:
    case DO_PRINT_TAB:    return do_print(b, s);
    case DO_INPUT:
        b->asks = b->step;
        return ask(b);
    case DO_INPUT_NUMBER:
        /* basic_answer has looked at all of them. */
        part = next_part(b, 0, &count, &comma);
        if (!is_number(part, count, &b->numbers[s->c]))
            set_whole(&b->numbers[s->c], 0);
        return 10;
    case DO_INPUT_TEXT:
        part = next_part(b, s->x, &count, &comma);
        push_text(b, text_of(b, part, count));
        return 10;

    case DO_RND:          return random(b, s);
    case DO_RANDOMIZE:    return randomize(b, s);
    case DO_TIMER:
        return give_number(b, s, b->host.ticks(b->host.data) / 100.0);
    case DO_LEN:
        count = chars_of(top_text(b));
        drop_text(b);
        return give_whole(b, s, count);
    case DO_LEFT:         return part_of_top(b, 0, whole_part(n));
    case DO_RIGHT:
        count = min(max(whole_part(n), 0), chars_of(top_text(b)));
        return part_of_top(b, chars_of(top_text(b)) - count, count);
    case DO_MID:          return middle(b, s);
    case DO_CHR:          return character(b, s);
    case DO_ASC:          return code_of(b, s);
    case DO_STR:          return text_of_number(b, s);
    case DO_VAL:          return value_of_text(b, s);
    case DO_UPPER:        return change_case(b, 1);
    case DO_LOWER:        return change_case(b, 0);
    case DO_INSTR:        return search(b, s);
    case DO_STRING:       return repeat(b, whole_part(n));
    case DO_SPACE:
        push_text(b, text_of(b, " ", 1));
        return repeat(b, whole_part(n));
    case DO_TIME:         return date_or_time(b, 0);
    case DO_DATE:         return date_or_time(b, 1);
    case DO_INKEY:        return inkey(b);

    case DO_PAUSE:        return wait_seconds(b, n);
    case DO_CLS:
        b->host.cls(b->host.data);
        b->column = 0;
        return 20;
    case DO_LOCATE:
        count = min(max(whole_part(&b->numbers[s->b]), 1), 10000);
        b->host.locate(b->host.data, min(max(whole_part(n), 1), 10000),
                       count);
        b->column = min(count, cols_of(b, 0)) - 1;
        return 10;
    case DO_CATCH:        return on_error(b, s);
    case DO_ERROR:        return cause_error(b, s);
    case DO_ERROR_TEXT:
        part = last_mistake(b);
        push_text(b, text_of(b, part, (int)strlen(part)));
        return 10;
    }
    return calculate(b, s);
}
