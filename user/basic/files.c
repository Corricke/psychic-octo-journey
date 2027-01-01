#include "inside.h"

/*
 * Files. OPEN FOR INPUT reads all of one at once, and what is written is kept
 * here until CLOSE or END gives it to the host in one piece. So a mistake or
 * the end of the power leaves the old file as it was, and a program can read
 * a file and write it again without thinking of it.
 */

/* ---- names and numbers -------------------------------------------------- */

/* A name and what is in a file can be anything, but a sentence is one line. */
static void in_one_line(char *text, int n)
{
    for (int i = 0; i < n; i++)
        if ((unsigned char)text[i] < ' ' || text[i] == 0x7F)
            text[i] = ' ';
}

/* The end of a path is what matters. */
const char *basic_name(char text[BASIC_NAME], const char *name)
{
    int more = (int)strlen(name) - (BASIC_NAME - 1);
    if (more > 0)
        name += more + 3;
    while (more > 0 && !is_first_byte(*name))
        name++;
    snprintf(text, BASIC_NAME, "%s%s", more > 0 ? "..." : "", name);
    in_one_line(text, (int)strlen(text));
    return text;
}

static int number_of(const struct basic *b, const struct file *f)
{
    return (int)(f - b->files) + 1;
}

/* The one with the number at this place, open or not. */
static struct file *numbered(struct basic *b, int place)
{
    int i = whole_part(&b->numbers[place]);
    char text[NUMBER_TEXT];
    if (i >= 1 && i <= FILES)
        return &b->files[i - 1];
    number_text(text, &b->numbers[place]);
    stop(b, NOT_OPEN, "a file has a number from 1 to %d, not %s.", FILES,
         text);
    return 0;
}

static struct file *file_to_read(struct basic *b, int place)
{
    struct file *f = numbered(b, place);
    if (f && f->way == FOR_INPUT)
        return f;
    if (f && !f->way)
        stop(b, NOT_OPEN, "file #%d isn't open.", number_of(b, f));
    else if (f)
        stop(b, WRONG_WAY, "file #%d is open for %s, so nothing can be read "
                           "from it.", number_of(b, f),
             f->way == FOR_OUTPUT ? "OUTPUT" : "APPEND");
    return 0;
}

struct file *file_to_write(struct basic *b, int place)
{
    struct file *f = numbered(b, place);
    if (f && !f->way)
        stop(b, NOT_OPEN, "file #%d isn't open.", number_of(b, f));
    else if (f && f->way == FOR_INPUT)
        stop(b, WRONG_WAY, "file #%d is open for INPUT, so nothing can be "
                           "written to it.", number_of(b, f));
    else
        return f;
    return 0;
}

/* The name on the stack, for a file that has to be there or is wanted. */
static const char *name_there(struct basic *b)
{
    const char *name = chars_in(b->stack[b->top - 1]);
    if (!*name)
        stop(b, BAD_NAME, "the name of this file is empty.");
    return *name ? name : 0;
}

/* What the host has said, if that is something. */
static int failed(struct basic *b, const char *name, const char *wrong)
{
    char text[BASIC_NAME];
    basic_name(text, name);
    if (wrong && *wrong)
        host_says(b, wrong);
    else if (wrong)
        stop(b, NO_FILE, "there is no file %s.\nEXISTS(\"%s\") tells whether "
                         "there is one.", text, text);
    return wrong != 0;
}

/* Is a file of this name being written? Then nobody else can have it. */
static struct file *writer_of(struct basic *b, const char *name)
{
    for (int i = 0; i < FILES; i++)
        if (b->files[i].way > FOR_INPUT &&
            same_name(b->files[i].name->s, name))
            return &b->files[i];
    return 0;
}

static int is_open(struct basic *b, const struct file *f)
{
    char text[BASIC_NAME];
    return stop(b, IS_OPEN, "%s is open already: CLOSE #%d comes first.",
                basic_name(text, f->name->s), number_of(b, f));
}

/* ---- memory for it ------------------------------------------------------ */

int add_to_file(struct basic *b, struct file *f, const char *s, int n)
{
    int size = f->size + n;
    char text[BASIC_NAME];
    if (!n)
        return 1;
    if (size >= f->room) {
        /* Twice as much, so that this doesn't come too often. */
        int room = max(2 * size, 256);
        char *new = take_memory(b, (size_t)room);
        if (!new)
            new = take_memory(b, (size_t)(room = size + size / 8 + 1));
        if (!new)
            return stop(b, NO_MEMORY, "%s is too large: there isn't enough "
                                      "memory for it.",
                        basic_name(text, f->name->s));
        if (f->bytes)
            memcpy(new, f->bytes, (size_t)f->size);
        give_memory(b, f->bytes);
        f->bytes = new;
        f->room = room;
    }
    memcpy(f->bytes + f->size, s, (size_t)n);
    f->size = size;
    f->bytes[size] = '\0';
    return 1;
}

int basic_take(struct basic *b, const char *bytes, int n)
{
    return add_to_file(b, b->taking, bytes, n);
}

void begin_with(struct file *f)
{
    f->size_before = f->size;
    f->column_before = f->column;
}

void undo(struct file *f)
{
    f->column = f->column_before;
    if (f->bytes)
        f->bytes[f->size = f->size_before] = '\0';
}

/* ---- OPEN, CLOSE and KILL ----------------------------------------------- */

static void forget_file(struct basic *b, struct file *f)
{
    release_text(b, f->name);
    give_memory(b, f->bytes);
    memset(f, 0, sizeof(*f));
    if (b->mistake.moved == &f->at)     /* the next one has other things */
        b->mistake.moved = 0;
}

static int open_file(struct basic *b, const struct step *s)
{
    struct file *f = numbered(b, s->a), *other;
    const char *name = f ? name_there(b) : 0, *wrong;
    if (!name)
        return 0;
    while ((other = f->way ? f : writer_of(b, name))) {
        if (!other->unsaved)
            return is_open(b, other);
        forget_file(b, other);  /* CLOSE has had its chance */
    }

    f->way = s->x;
    f->name = b->stack[--b->top];
    if (s->x != FOR_INPUT) {
        wrong = b->host.write(b->host.data, name, 0, 0, s->x == FOR_APPEND);
    } else {
        b->taking = f;
        wrong = b->host.read(b->host.data, name, b);
        /* Other systems may write a mark in front. */
        f->at = f->size ? utf8_mark(f->bytes, (uint32_t)f->size) : 0;
    }
    if (failed(b, name, wrong) || b->state == BASIC_MISTAKE)
        forget_file(b, f);
    return OTHERS_TURN;
}

/* If it can't be saved it stays open, and nothing is lost: the program can try
 * again. So does its end, but if the program knows of it already, that is no
 * mistake any more. */
static int close_file(struct basic *b, struct file *f, int at_end)
{
    const char *wrong = f->way == FOR_INPUT ? 0 :
        b->host.write(b->host.data, f->name->s, f->bytes ? f->bytes : "",
                      f->size, f->way == FOR_APPEND);
    if (wrong && !(at_end && f->unsaved)) {
        f->unsaved = 1;
        host_says(b, wrong);
    } else {
        forget_file(b, f);
    }
    return OTHERS_TURN;
}

/* If there is a mistake with one, this does all others at once: nobody may
 * come back for them. */
int close_next(struct basic *b, int at_end)
{
    for (struct file *f = b->files; f < b->files + FILES; f++) {
        if (!f->way)
            continue;
        close_file(b, f, at_end);
        if (b->state != BASIC_MISTAKE)
            return 1;
    }
    return 0;
}

/* To close one that isn't open does no harm. */
static int close_files(struct basic *b, const struct step *s)
{
    struct file *f;
    if (!s->x) {
        b->again = close_next(b, 0);
        return OTHERS_TURN;
    }
    f = numbered(b, s->a);
    return f && f->way ? close_file(b, f, 0) : 1;
}

static int remove_file(struct basic *b)
{
    const char *name = name_there(b);
    const struct file *writer = name ? writer_of(b, name) : 0;
    if (!name)
        return 0;
    if (writer && !writer->unsaved)     /* else that may make room for it */
        return is_open(b, writer);
    if (failed(b, name, b->host.remove(b->host.data, name)))
        return 0;
    release_text(b, b->stack[--b->top]);
    return OTHERS_TURN;
}

static int exists(struct basic *b, const struct step *s)
{
    struct text *name = b->stack[--b->top];
    set_whole(&b->numbers[s->c],
              name && b->host.exists(b->host.data, name->s) ? -1 : 0);
    release_text(b, name);
    return 5000;                /* it's a look on the disk */
}

/* ---- WRITE # ------------------------------------------------------------ */

/* A text is in quotes and may have anything in it, also a new line: only
 * a quotation mark is written twice. */
static int write_text(struct basic *b, struct file *f, const struct text *t)
{
    const char *from = chars_in(t), *end = from + bytes_of(t);
    add_to_file(b, f, "\"", 1);
    for (const char *at = from; at < end; at++) {
        if (*at == '"') {
            add_to_file(b, f, from, (int)(at + 1 - from));
            from = at;
        }
    }
    add_to_file(b, f, from, (int)(end - from));
    add_to_file(b, f, "\"", 1);
    return 10 + bytes_of(t) / 2;
}

static int write_value(struct basic *b, const struct step *s)
{
    struct file *f = file_to_write(b, s->b);
    char text[NUMBER_TEXT];
    int cost;
    if (!f)
        return 0;
    if (s->x)
        add_to_file(b, f, ",", 1);
    else
        begin_with(f);
    if (s->op == DO_WRITE_TEXT) {
        cost = write_text(b, f, b->stack[b->top - s->a]);
        drop_texts(b, b->top - s->c);
    } else {
        exact_text(text, &b->numbers[s->a]);
        add_to_file(b, f, text, (int)strlen(text));
        cost = 10 + 6 * text_cost(&b->numbers[s->a]);
    }
    if (b->state == BASIC_MISTAKE)
        undo(f);
    return cost;
}

/* ---- INPUT # ------------------------------------------------------------ */

/* What a mistake with INPUT # says at its end, if this isn't the first value
 * of the statement: then the file was probably written with PRINT #. */
static const char *advice(const struct step *s)
{
    return s->x ? "\nWRITE # writes values as INPUT # reads them." : "";
}

/* What isn't a number, and can be anything. Nobody wants to see all of it. */
static int no_number(struct basic *b, const struct step *step,
                     const struct file *f, const char *s, int length)
{
    char some[44], text[40], name[BASIC_NAME];
    int n = min(length, (int)sizeof(some) - 1);
    memcpy(some, s, (size_t)n);
    some[n] = '\0';
    in_one_line(some, n);
    snprintf(text, sizeof(text), "%s", some);   /* whole characters */
    return stop(b, WRONG_TYPE, "this INPUT needs a number, but %s has \"%s\" "
                               "here.%s", basic_name(name, f->name->s), text,
                advice(step));
}

/* Is there more to read? If not, that is a mistake. */
static int has_more(struct basic *b, const struct step *s,
                    const struct file *f)
{
    char text[BASIC_NAME];
    if (f->at < f->size)
        return 1;
    basic_name(text, f->name->s);
    if (s->x)
        return stop(b, NO_MORE, "%s has too few values for this INPUT.%s",
                    text, advice(s));
    return stop(b, NO_MORE, "there is no more to read in %s.\nEOF(%d) tells "
                            "when.", text, number_of(b, f));
}

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* The rest of the line, without its end: returns how long that is. */
static int rest_of_line(const struct file *f, int at)
{
    int from = at;
    while (at < f->size && f->bytes[at] != '\n')
        at++;
    if (at < f->size && at > from && f->bytes[at - 1] == '\r')
        at--;
    return at - from;
}

/*
 * The next value. It ends with its line or at a comma, a number also at a
 * space, and what begins with a quotation mark only at the second one, even if
 * that is in another line. Returns where it is, its length and whether it was
 * in quotes; f->at goes on behind it.
 */
static const char *next_value(struct file *f, int is_text, int *length,
                              int *quoted)
{
    const char *s = f->bytes;
    int at = f->at, from;
    /* An empty line is an empty text, but no number. Behind a comma it isn't
     * empty: then there is nothing between that and the end of the line. */
    int over = !is_text && !(at && s[at - 1] == ',');
    while (is_blank(s[at]) || (over && s[at] == '\n'))
        at++;
    from = at;
    *quoted = s[at] == '"';
    if (*quoted) {
        from = ++at;
        while (at < f->size && (s[at] != '"' || s[at + 1] == '"'))
            at += s[at] == '"' ? 2 : 1;
        *length = at - from;
        if (at++ >= f->size)    /* the second one is missing */
            at = from + (*length = rest_of_line(f, from));
    } else {
        while (at < f->size && s[at] != ',' && s[at] != '\n' &&
               (is_text || !is_blank(s[at])))
            at++;
        *length = at - from;
        if (s[at] == '\n' && at > from && s[at - 1] == '\r')
            --*length;
    }
    while (is_blank(s[at]))
        at++;
    f->at = at + (s[at] == ',' || s[at] == '\n');
    return s + from;
}

static int read_number_there(struct basic *b, const struct step *step,
                             struct file *f)
{
    union number *to = &b->numbers[step->c];
    int begin = f->at, length, quoted;
    const char *s = next_value(f, 0, &length, &quoted);
    if (!length)
        set_whole(to, 0);
    else if (length > TEXT_MOST || !is_number(s, length, to))
        return no_number(b, step, f, s, length);
    return 10 + (f->at - begin) / 8 + (length ? reading_cost(s, length) : 0);
}

static int push_bytes(struct basic *b, const struct file *f, const char *s,
                      int length, int quoted)
{
    char name[BASIC_NAME];
    struct text *t;
    int bytes = length;
    for (int i = 0; quoted && i < length; i++) {
        if (s[i] == '"') {      /* and there is another one behind it */
            bytes--;
            i++;
        }
    }
    if (bytes > TEXT_MOST)
        return stop(b, TOO_LONG, "a text can't have more than %d bytes, but "
                                 "%s has a longer one here.", TEXT_MOST,
                    basic_name(name, f->name->s));
    if (bytes < length) {
        t = new_text(b, bytes);
        if (!t)
            return 0;
        unquote(t->s, s, length);
        set_chars(t);
    } else {
        t = text_of(b, s, length);
    }
    b->stack[b->top++] = t;
    return 1;
}

static int read_value(struct basic *b, const struct step *s)
{
    struct file *f = file_to_read(b, s->a);
    if (f && !s->x)
        set_whole(&b->numbers[s->b], f->at);
    if (!f || !has_more(b, s, f))
        return 0;
    if (s->op == DO_FILE_NUMBER)
        return read_number_there(b, s, f);

    int begin = f->at, length, quoted = 0;
    const char *from = f->bytes + begin;
    if (s->op == DO_FILE_TEXT) {
        from = next_value(f, 1, &length, &quoted);
    } else {
        length = rest_of_line(f, begin);
        f->at += length + (f->bytes[begin + length] == '\r');
        f->at += f->at < f->size;       /* the newline */
    }
    push_bytes(b, f, from, length, quoted);
    return 10 + (f->at - begin) / 8;
}

/* ---- all of them -------------------------------------------------------- */

int do_file(struct basic *b, const struct step *s)
{
    const struct file *f;
    switch (s->op) {
    case DO_OPEN:   return open_file(b, s);
    case DO_CLOSE:  return close_files(b, s);
    case DO_KILL:   return remove_file(b);
    case DO_EXISTS: return exists(b, s);
    case DO_EOF:
        f = file_to_read(b, s->a);
        if (f)
            set_whole(&b->numbers[s->c], f->at < f->size ? 0 : -1);
        return 1;
    case DO_WRITE:
    case DO_WRITE_TEXT:
        return write_value(b, s);
    }
    return read_value(b, s);
}
