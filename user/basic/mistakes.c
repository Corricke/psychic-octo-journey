#include "inside.h"

/*
 * What happens when something goes wrong while a program runs. Usually that
 * is its end, and the host shows the sentence. After ON ERROR it goes on: with
 * the next statement, or somewhere else, with the handler, until RESUME.
 *
 * The calls stay as they are meanwhile. The handler of a routine, or of what
 * is outside of them, can begin while others wait that were called from there,
 * and RESUME finds them again. A handler can't be interrupted by another
 * mistake: that is the end.
 */

/* ---- the last mistake --------------------------------------------------- */

/* The line that this step belongs to. */
static const struct line *line_of(const struct basic *b, int step)
{
    int low = 0, high = b->line_count;
    while (high - low > 1) {
        int middle = (low + high) / 2;
        if (b->lines[middle].start <= step)
            low = middle;
        else
            high = middle;
    }
    return b->line_count ? &b->lines[low] : 0;
}

int stopped(struct basic *b, int number)
{
    const struct line *line = line_of(b, b->step);
    char *advice = strchr(b->message, '\n');
    if (advice)
        *advice = b->handler.w.i ? '\0' : ' ';
    b->state = BASIC_MISTAKE;
    b->number = number;
    b->line = line ? line->line : 0;
    b->line_number = line ? line->number : -1;
    return 0;
}

int memory_is_full(struct basic *b)
{
    return stop(b, NO_MEMORY, "there isn't enough memory for this.");
}

int host_says(struct basic *b, const char *wrong)
{
    int number = 0;
    while (is_digit(*wrong))
        number = number * 10 + (*wrong++ - '0');
    return stop(b, number ? number : BAD_VALUE, "%s",
                wrong + (*wrong == ' '));
}

int basic_line(const struct basic *b)
{
    return b->line;
}

/* Would ON ERROR have helped if the handler had said RESUME before? */
static int is_too_early(const struct basic *b)
{
    return b->mistake.works && b->handler.w.i > 0;
}

/* The number that a line has in an old program is not the one that an editor
 * counts, so it is said as well. */
const char *basic_mistake(struct basic *b)
{
    char number[24] = "";
    if (!b->line)
        return b->message;
    if (b->line_number >= 0 && b->line_number != b->line)
        snprintf(number, sizeof(number), " (%d)", b->line_number);
    snprintf(b->sentence, sizeof(b->sentence), "Line %d%s: %s%s", b->line,
             number, b->message, is_too_early(b) ?
             " ON ERROR works again only after a RESUME." : "");
    return b->sentence;
}

/* ---- ON ERROR and ERROR ------------------------------------------------- */

/* A handler works: is this in there, and not in a routine that it calls? */
static int in_handler(const struct basic *b)
{
    int i = b->depth;
    while (i > b->mistake.depth && b->calls[i - 1].routine < 0)
        i--;
    return i <= b->mistake.depth;
}

/* The handler doesn't know what to do either. */
static int give_up(struct basic *b)
{
    b->handler.w.i = 0;
    b->state = BASIC_MISTAKE;
    return 0;
}

static void set_variables(struct basic *b, int number, int line)
{
    if (b->err)
        set_whole(&b->numbers[b->err], number);
    if (b->erl)
        set_whole(&b->numbers[b->erl], line);
}

/* A handler has said ON ERROR. That is meant for its own routine, but others
 * that were called from there may bring back the old one at their end. */
static void change_calls(struct basic *b, const union number *old)
{
    int at = b->mistake.saved_top;
    for (int i = b->mistake.depth; i > b->mistake.under; i--) {
        int routine = b->calls[i - 1].routine;
        if (routine < 0)
            continue;
        if (b->routines[routine].catches) {
            union number *kept = &b->saved[--at];
            if (kept->w.i == old->w.i && kept->w.tag == old->w.tag)
                copy_number(kept, &b->handler);
        }
        at -= b->routines[routine].number_count;
    }
}

int on_error(struct basic *b, const struct step *s)
{
    const union number old = b->handler;
    int inside = b->mistake.works && in_handler(b);
    if (s->x == THE_SAME && inside && old.w.i > 0)
        return give_up(b);
    b->handler.w.i = s->x == THE_NEXT ? NEXT_ONE : s->c;
    b->handler.w.tag = s->a;
    if (inside)
        change_calls(b, &old);
    if (s->x == THE_NEXT) {     /* so that ERR tells whether there was one */
        b->number = 0;
        set_variables(b, 0, 0);
    }
    return 5;
}

/* What such a mistake is, if nobody knows more about it. */
static const struct {
    int number;
    const char *is;
} usual[] = {
    { NO_GOSUB, "there is no GOSUB for this RETURN." },
    { NO_DATA, "there is no more DATA to READ." },
    { BAD_VALUE, "this value isn't possible here." },
    { TOO_BIG, "the result is too big." },
    { NO_MEMORY, "there isn't enough memory for this." },
    { OUTSIDE, "this is outside of the array." },
    { BY_ZERO, "a division by 0 has no result." },
    { WRONG_TYPE, "a text can't be used as a number." },
    { TOO_LONG, "this text is too long." },
    { NO_MISTAKE, "there is no mistake for this RESUME." },
    { TOO_DEEP, "there are too many calls." },
    { NOT_OPEN, "there is no open file with this number." },
    { NO_FILE, "there is no such file." },
    { WRONG_WAY, "this file is open for something else." },
    { IS_OPEN, "this file is open already." },
    { DISK_FULL, "the disk is full." },
    { NO_MORE, "there is no more to read." },
    { BAD_NAME, "no file can have this name." },
    { NOT_ALLOWED, "this isn't allowed." },
    { DISK_ERROR, "the disk can't be read or written." },
    { NO_FOLDER, "there is no such folder." },
};

int cause_error(struct basic *b, const struct step *s)
{
    int n = whole_part(&b->numbers[s->a]);
    if (n < 1 || n > 255)
        return stop(b, BAD_VALUE, "ERROR goes from 1 to 255.");
    if (s->a == b->err && n == b->number)       /* ERROR ERR: the same again */
        return b->mistake.works && in_handler(b) &&
               b->handler.w.i != NEXT_ONE ? give_up(b) : stopped(b, n);
    for (unsigned i = 0; i < sizeof(usual) / sizeof(usual[0]); i++)
        if (usual[i].number == n)
            stop(b, n, "%s", usual[i].is);
    return stop(b, n, "this is ERROR %d.", n);
}

const char *last_mistake(const struct basic *b)
{
    int is_over = !b->number ||
                  (b->err && !whole_part(&b->numbers[b->err]));
    return is_over ? "" : b->message;
}

/* ---- going on ----------------------------------------------------------- */

static const struct statement *statement_of(const struct basic *b, int step)
{
    int low = 0, high = b->statement_count;
    while (high - low > 1) {
        int middle = (low + high) / 2;
        if (b->statements[middle].start <= step)
            low = middle;
        else
            high = middle;
    }
    return &b->statements[low];
}

/* Does this step read from DATA or a file? Then this is what it moves on. Null
 * if not, or if that file isn't open to be read. */
static int *moved_by(struct basic *b, const struct step *s)
{
    if (s->op == DO_READ_NUMBER || s->op == DO_READ_TEXT)
        return &b->item;
    if (s->op < DO_FILE_NUMBER || s->op > DO_FILE_LINE)
        return 0;
    int n = whole_part(&b->numbers[s->a]);
    return n >= 1 && n <= FILES && b->files[n - 1].way == FOR_INPUT ?
           &b->files[n - 1].at : 0;
}

/* With RESUME a statement reads all once more that it has read. But what was
 * wrong itself is passed over, or a program that reads until EOF might never
 * end. */
static void note_reading(struct basic *b)
{
    const struct step *last = &b->code[b->step];
    const struct step *s = &b->code[statement_of(b, b->step)->start];
    int *moved = moved_by(b, last);
    b->mistake.moved = 0;
    if (moved && (b->number == WRONG_TYPE || b->number == TOO_LONG))
        return;
    while (s < last && (s->x || !moved_by(b, s)))
        s++;
    moved = s->x ? 0 : moved_by(b, s);
    if (moved) {
        b->mistake.moved = moved;
        b->mistake.from = b->numbers[s->b].w.i;
        b->mistake.to = *moved;
    }
}

static const struct places *places_between(const struct basic *b)
{
    int whose = b->mistake.whose;
    return whose ? &b->routines[whose - 1].between : &b->between;
}

/*
 * Get ready for the handler. If a routine has made the mistake that was called
 * from where the handler is, an expression there may wait for its value, with
 * numbers in places that the handler needs itself. So these are put away. 0 if
 * there is no memory for that.
 */
static int begin_handler(struct basic *b)
{
    int whose = (int)b->handler.w.tag, under = b->depth;
    for (int i = b->depth; i; i--) {
        if (b->calls[i - 1].routine < 0)
            continue;
        if (b->calls[i - 1].routine == whose - 1)
            break;
        under = i - 1;
    }
    b->mistake.whose = whose;
    b->mistake.step = b->step;
    b->mistake.depth = b->depth;
    b->mistake.under = under;
    b->mistake.saved_top = b->saved_top;
    note_reading(b);
    if (under < b->depth) {
        const struct places *between = places_between(b);
        if (!need_texts(b, whose ? b->routines[whose - 1].text_need
                                 : b->text_need) ||
            !need_numbers(b, between->count))
            return 0;
        for (int i = 0; i < between->count; i++)
            copy_number(&b->saved[b->saved_top++],
                        &b->numbers[b->slots[between->first + i]]);
    }
    b->mistake.works = 1;
    return 1;
}

void go_on(struct basic *b)
{
    int to = b->handler.w.i;
    if (!to || (b->mistake.works && to != NEXT_ONE))
        return;
    /* There is nothing behind END. If that can't save a file, somebody has to
     * hear of it. */
    if (to == NEXT_ONE && b->code[b->step].op == DO_END)
        return;
    const struct statement *s = statement_of(b, b->step);
    drop_texts(b, first_text(b));
    b->again = b->done = 0;
    if (to != NEXT_ONE && !begin_handler(b))
        return;
    set_variables(b, b->number,
                  b->line_number < 0 ? b->line : b->line_number);
    b->step = to == NEXT_ONE ? s->behind : to;
    b->state = BASIC_RUNS;
}

/* A GOSUB of its own can also end with EXIT SUB. */
int leaves_handler(const struct basic *b, const struct step *s)
{
    return s->op == DO_LEAVE ? in_handler(b) : b->depth <= b->mistake.depth;
}

/* What has waited for the handler is left, too, and all that waits for that. */
void leave_handler(struct basic *b)
{
    b->saved_top = b->mistake.saved_top;
    while (b->depth > b->mistake.under)
        break_off_call(b);
    drop_texts(b, first_text(b));
    b->mistake.works = 0;
}

/* RESUME: this statement begins again, as if nothing had happened. */
static void try_again(struct basic *b, const struct statement *s)
{
    int *moved = b->mistake.moved;
    if (moved && *moved == b->mistake.to)       /* the handler hasn't read */
        *moved = b->mistake.from;
    if (b->code[s->start].op == DO_END)         /* tell it once more */
        for (int i = 0; i < FILES; i++)
            b->files[i].unsaved = 0;
    b->step = s->start;
}

int resume(struct basic *b, const struct step *s)
{
    const struct statement *old = statement_of(b, b->mistake.step);
    const struct places *between = places_between(b);
    if (!b->mistake.works) {
        /* The program has run into its handler, and would do so again. */
        b->handler.w.i = 0;
        return stop(b, NO_MISTAKE, "there is no mistake for this RESUME. An "
                                   "END in front of the handler keeps the "
                                   "program out of it.");
    }
    if (!in_handler(b))
        return stop(b, BAD_VALUE, "RESUME can't be in a SUB or FUNCTION that "
                                  "the handler calls.");
    b->depth = b->mistake.depth;
    if (s->x == ELSEWHERE) {
        leave_handler(b);
        b->step = s->c;
        return 1;
    }
    if (b->mistake.under < b->depth)
        for (int i = 0; i < between->count; i++)
            copy_number(&b->numbers[b->slots[between->first + i]],
                        &b->saved[b->mistake.saved_top + i]);
    b->saved_top = b->mistake.saved_top;
    b->mistake.works = 0;
    if (s->x == THE_NEXT)
        b->step = old->behind;
    else
        try_again(b, old);
    return 1;
}
