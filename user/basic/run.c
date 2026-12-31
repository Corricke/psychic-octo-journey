#include "inside.h"

/* ---- arithmetic --------------------------------------------------------- */

/* A step whose numbers have no result. */
static void no_result(struct basic *b, const struct step *s)
{
    static const char *const signs[] = {
        "+", "-", "*", "/", "\\", "MOD", "^"
    };
    char x[NUMBER_TEXT], y[NUMBER_TEXT];
    const union number *first = &b->numbers[s->a], *second = &b->numbers[s->b];
    int none = 0;               /* or is it just too big? */
    if (s->op == DO_DIVIDE || s->op == DO_WHOLE_DIVIDE || s->op == DO_MOD)
        none = value_of(second) == 0 ? BY_ZERO : 0;
    else if (s->op == DO_POWER)
        none = value_of(first) == 0 ? BY_ZERO :
               floor(value_of(second)) != value_of(second) ? BAD_VALUE : 0;
    if (none) {
        number_text(x, first);
        number_text(y, second);
        stop(b, none, "%s %s %s has no result.", x, signs[s->op - DO_ADD], y);
    } else if (s->op >= DO_NOT && s->op <= DO_XOR) {
        stop(b, TOO_BIG, "NOT, AND, OR and XOR need numbers below "
                         "2147483648.");
    } else {
        stop(b, TOO_BIG, "the result is too big.");
    }
}

static double power(double x, double y)
{
    /* Exact as long as it can be: 10 ^ 2 has to be 100. */
    if (floor(y) == y && fabs(y) <= 1024) {
        long double all = 1, square = x;
        for (int n = (int)fabs(y); n; n >>= 1, square *= square)
            if (n & 1)
                all *= square;
        return (double)(y < 0 ? 1 / all : all);
    }
    return pow(x, y);
}

/* What isn't done by whole numbers alone. 0 if there is no result. */
static int calculate(int op, const union number *a, const union number *b,
                     union number *to)
{
    double x = value_of(a), y = value_of(b), r;
    switch (op) {
    case DO_ADD:      r = x + y; break;
    case DO_SUBTRACT: r = x - y; break;
    case DO_MULTIPLY: r = x * y; break;
    case DO_NEGATE:   r = -x; break;
    case DO_POWER:
        if (x == 0 && y < 0)
            return 0;
        r = power(x, y);
        break;
    default:
        if (y == 0)
            return 0;
        if (op == DO_MOD) {
            r = fmod(x, y);
            break;
        }
        r = x / y;
        if (op == DO_WHOLE_DIVIDE)
            r = r < 0 ? ceil(r) : floor(r);
    }
    return set_number(to, r);
}

/* The same for a comparison, by the bits of one of 1: less, 2: equal and 4:
 * more. */
static int is_so(const union number *a, const union number *b, int which)
{
    double x = value_of(a), y = value_of(b);
    return which & (x < y ? 1 : x > y ? 4 : 2);
}

static int bits_of(const union number *n, int *bits)
{
    *bits = whole_part(n);
    return is_whole(n) || (n->d > -2147483648.0 && n->d < 2147483648.0);
}

/* ---- calls -------------------------------------------------------------- */

int more_texts(struct basic *b, int count)
{
    while (b->top + count > b->stack_room)
        if (!grow_list(b, &b->stack, &b->stack_room, b->stack_room,
                       sizeof(*b->stack)))
            return 0;
    return 1;
}

int more_numbers(struct basic *b, int count)
{
    while (b->saved_top + count > b->saved_room)
        if (!grow_list(b, &b->saved, &b->saved_room, b->saved_room,
                       sizeof(*b->saved)))
            return 0;
    return 1;
}

static int go_down(struct basic *b, int routine, int back, int result)
{
    if (b->depth == MOST_CALLS)
        return routine < 0 ?
            stop(b, TOO_DEEP, "there are too many GOSUBs without a "
                              "RETURN.") :
            stop(b, TOO_DEEP, "%s calls itself again and again.",
                 b->names + b->routines[routine].name);
    if (!grow_list(b, &b->calls, &b->call_room, b->depth, sizeof(*b->calls)))
        return 0;
    b->calls[b->depth++] = (struct call){
        back, 0, (short)routine, (unsigned short)result
    };
    return 1;
}

/*
 * All variables have one place for the whole time. A routine that is called
 * puts away what is in its own, and brings it back at the end. So it doesn't
 * matter whether it has been called already.
 */
static int begin_call(struct basic *b, const struct step *s)
{
    const struct routine *r = &b->routines[s->a];
    const unsigned short *numbers = b->slots + r->numbers;
    const unsigned short *texts = b->slots + r->texts;
    const struct step *more = s;
    union number args[MOST_ARGS];
    int skip = (r->number_args + 2) / 3;

    if (!need_numbers(b, r->number_count + 1) ||
        !need_texts(b, r->text_count + r->text_need) ||
        !go_down(b, s->a, (int)(s - b->code) + 1 + skip, s->c))
        return 0;

    for (int i = 0; i < r->number_args; i++) {
        int place = i % 3;
        more += !place;
        copy_number(&args[i], &b->numbers[place == 0 ? more->a :
                                          place == 1 ? more->b : more->c]);
    }
    for (int i = 0; i < r->number_count; i++) {
        union number *n = &b->numbers[numbers[i]];
        copy_number(&b->saved[b->saved_top++], n);
        if (i < r->number_args)
            copy_number(n, &args[i]);
        else
            set_whole(n, 0);
    }
    if (r->catches)             /* until its ON ERROR, that of the caller */
        copy_number(&b->saved[b->saved_top++], &b->handler);
    /* The arguments are on the stack already. */
    for (int i = 0; i < r->text_count; i++) {
        struct text **place = &b->texts[texts[i]], *old = *place;
        if (i < r->text_args) {
            struct text **arg = &b->stack[b->top - r->text_args + i];
            *place = *arg;
            *arg = old;
        } else {
            *place = 0;
            b->stack[b->top + i - r->text_args] = old;
        }
    }
    b->top += r->text_count - r->text_args;
    b->calls[b->depth - 1].top = b->top;
    return 1;
}

/* A routine is over: what was in its places before comes back. */
static inline void put_back(struct basic *b, const struct routine *r)
{
    if (r->catches)
        copy_number(&b->handler, &b->saved[--b->saved_top]);
    for (int i = r->number_count - 1; i >= 0; i--)
        copy_number(&b->numbers[b->slots[r->numbers + i]],
                    &b->saved[--b->saved_top]);
    for (int i = r->text_count - 1; i >= 0; i--) {
        struct text **place = &b->texts[b->slots[r->texts + i]];
        release_text(b, *place);
        *place = b->stack[--b->top];
    }
}

/* RETURN, or the end of a routine. Returns where to go on, or 0. If this were a
 * part of take_steps, all other steps there would get slower. */
static __attribute__((noinline))
int end_call(struct basic *b, const struct step *s)
{
    const struct call *call;
    union number number;
    struct text *text = 0;
    int left = b->mistake.works && leaves_handler(b, s);
    if (!b->depth || (left && !b->mistake.under))
        return stop(b, NO_GOSUB, "there is no GOSUB for this RETURN.");

    set_whole(&number, 0);
    if (s->x == NUMBERS)
        copy_number(&number, &b->numbers[s->a]);
    else if (s->x == TEXTS)
        text = b->stack[--b->top];
    if (left)
        leave_handler(b);

    if (s->op == DO_LEAVE)
        while (b->calls[b->depth - 1].routine < 0)      /* a GOSUB in it */
            b->depth--;
    call = &b->calls[--b->depth];
    if (call->routine < 0)
        return call->back;
    const struct routine *r = &b->routines[call->routine];
    put_back(b, r);
    if (r->gives == NUMBERS)
        copy_number(&b->numbers[call->result], &number);
    else if (r->gives == TEXTS)
        b->stack[b->top++] = text;
    return call->back;
}

void drop_texts(struct basic *b, int top)
{
    while (b->top > top)
        release_text(b, b->stack[--b->top]);
}

void break_off_call(struct basic *b)
{
    const struct call *call = &b->calls[--b->depth];
    if (call->routine < 0)
        return;
    drop_texts(b, call->top);
    put_back(b, &b->routines[call->routine]);
}

int first_text(const struct basic *b)
{
    int i = b->depth;
    while (i && b->calls[i - 1].routine < 0)
        i--;
    return i ? b->calls[i - 1].top : 0;
}

/* ---- arrays ------------------------------------------------------------- */

/* The place of an element, or -1. */
static int place_in(struct basic *b, const struct step *s)
{
    const struct array *a = &b->arrays[s->a];
    int at[3] = { s->b, 0, 0 };
    unsigned place = 0;
    if (s->x > 1) {
        at[1] = s[1].a;
        at[2] = s[1].b;
    }
    if (!a->data) {
        stop(b, OUTSIDE, "the DIM of %s has to come first.",
             b->names + a->name);
        return -1;
    }
    for (int i = 0; i < s->x; i++) {
        int index = whole_part(&b->numbers[at[i]]);
        if ((unsigned)index >= a->size[i]) {
            char text[3][NUMBER_TEXT] = { "", "", "" };
            for (int k = 0; k < s->x; k++)
                number_text(text[k], &b->numbers[at[k]]);
            stop(b, OUTSIDE, "%s(%s%s%s%s%s) is outside of the array.",
                 b->names + a->name, text[0], s->x > 1 ? ", " : "", text[1],
                 s->x > 2 ? ", " : "", text[2]);
            return -1;
        }
        place = place * a->size[i] + (unsigned)index;
    }
    return (int)place;
}

/* ---- the loop ----------------------------------------------------------- */

/* Compare a and b: with whole numbers at once, or else as in is_so. */
#define COMPARES(sign, which)                                               \
    (is_whole(a) && is_whole(o) ? a->w.i sign o->w.i : is_so(a, o, which))
#define SAME (a->w.i == o->w.i && a->w.tag == o->w.tag)

static void take_steps(struct basic *b, int left)
{
    union number *const numbers = b->numbers;
    const struct step *const code = b->code;
    const struct step *next = code + b->step;
    struct text *text;
    int place, i;

    while (left-- > 0) {
        const struct step *s = next++;
        const union number *a = &numbers[s->a], *o = &numbers[s->b];
        union number *to = &numbers[s->c];

        switch (s->op) {
        case DO_COPY:
            copy_number(to, a);
            continue;

        /* Whole numbers stay whole, unless they get too big. */
        case DO_ADD:
            if (is_whole(a) && is_whole(o) &&
                !__builtin_sadd_overflow(a->w.i, o->w.i, &i)) {
                set_whole(to, i);
                continue;
            }
            goto by_double;
        case DO_SUBTRACT:
            if (is_whole(a) && is_whole(o) &&
                !__builtin_ssub_overflow(a->w.i, o->w.i, &i)) {
                set_whole(to, i);
                continue;
            }
            goto by_double;
        case DO_MULTIPLY:
            if (is_whole(a) && is_whole(o) &&
                !__builtin_smul_overflow(a->w.i, o->w.i, &i)) {
                set_whole(to, i);
                continue;
            }
            goto by_double;
        case DO_DIVIDE:
            /* The lowest int has no opposite, and may not be divided by -1. */
            if (is_whole(a) && is_whole(o) && o->w.i > 0 &&
                a->w.i % o->w.i == 0) {
                set_whole(to, a->w.i / o->w.i);
                continue;
            }
            goto by_double;
        case DO_WHOLE_DIVIDE:
            if (is_whole(a) && is_whole(o) && o->w.i > 0) {
                set_whole(to, a->w.i / o->w.i);
                continue;
            }
            goto by_double;
        case DO_MOD:
            if (is_whole(a) && is_whole(o) && o->w.i > 0) {
                set_whole(to, a->w.i % o->w.i);
                continue;
            }
            goto by_double;
        case DO_NEGATE:
            if (is_whole(a) && !__builtin_ssub_overflow(0, a->w.i, &i)) {
                set_whole(to, i);
                continue;
            }
            goto by_double;
        case DO_POWER:
            left -= 20;
        by_double:
            left -= 2;
            if (calculate(s->op, a, o, to))
                continue;
            b->step = (int)(s - code);
            no_result(b, s);
            return;

        case DO_NOT:
        case DO_AND:
        case DO_OR:
        case DO_XOR: {
            int x = 0, y = 0;
            if (!bits_of(a, &x) || (s->op != DO_NOT && !bits_of(o, &y))) {
                b->step = (int)(s - code);
                no_result(b, s);
                return;
            }
            set_whole(to, s->op == DO_NOT ? ~x : s->op == DO_AND ? x & y :
                          s->op == DO_OR ? x | y : x ^ y);
            continue;
        }

        case DO_EQUAL:     set_whole(to, -SAME); continue;
        case DO_NOT_EQUAL: set_whole(to, -!SAME); continue;
        case DO_LESS:      set_whole(to, -!!COMPARES(<, 1)); continue;
        case DO_NOT_LESS:  set_whole(to, -!!COMPARES(>=, 6)); continue;
        case DO_MORE_THAN: set_whole(to, -!!COMPARES(>, 4)); continue;
        case DO_NOT_MORE:  set_whole(to, -!!COMPARES(<=, 3)); continue;

        case DO_UNLESS_EQUAL:
            if (!SAME)
                next = code + s->c;
            continue;
        case DO_UNLESS_NOT_EQUAL:
            if (SAME)
                next = code + s->c;
            continue;
        case DO_UNLESS_LESS:
            if (!COMPARES(<, 1))
                next = code + s->c;
            continue;
        case DO_UNLESS_NOT_LESS:
            if (!COMPARES(>=, 6))
                next = code + s->c;
            continue;
        case DO_UNLESS_MORE_THAN:
            if (!COMPARES(>, 4))
                next = code + s->c;
            continue;
        case DO_UNLESS_NOT_MORE:
            if (!COMPARES(<=, 3))
                next = code + s->c;
            continue;

        case DO_JUMP:
            next = code + s->c;
            continue;
        case DO_JUMP_IF:
        case DO_JUMP_UNLESS:
            /* What isn't whole isn't 0. */
            if ((is_whole(a) && !a->w.i) == (s->op == DO_JUMP_UNLESS))
                next = code + s->c;
            continue;

        case DO_NEXT:
        case DO_FOR: {
            union number *count = &numbers[s->a];
            const union number *limit = o, *step = to;
            int goes_on;
            next = s + 2;
            if (s->op == DO_NEXT) {
                if (is_whole(count) && is_whole(step) &&
                    !__builtin_sadd_overflow(count->w.i, step->w.i, &i)) {
                    set_whole(count, i);
                } else if (!calculate(DO_ADD, count, step, count)) {
                    b->step = (int)(s - code);
                    no_result(b, s);
                    return;
                }
            } else if (!is_whole(step) && floor(step->d) != step->d) {
                /* FOR x = 0 TO 0.3 STEP 0.1 ends with 0.3, although the sum
                 * is a little more. After a million rounds it can be a
                 * hundred-thousandth of the step. */
                double end = value_of(limit) + step->d * 1e-4;
                if (!isinf(end))
                    set_number(&numbers[s->b], end);
            }
            if (is_whole(count) && is_whole(limit) && is_whole(step))
                goes_on = step->w.i < 0 ? count->w.i >= limit->w.i :
                                          count->w.i <= limit->w.i;
            else
                goes_on = is_so(count, limit, value_of(step) < 0 ? 6 : 3) > 0;
            if (goes_on == (s->op == DO_NEXT))
                next = code + s[1].c;
            continue;
        }
        case DO_MORE:
            continue;

        case DO_LOAD:
        case DO_STORE: {
            const struct array *array = &b->arrays[s->a];
            /* The usual case first. */
            if (s->x == 1 && is_whole(o) &&
                (unsigned)o->w.i < array->size[0]) {
                place = o->w.i;
            } else {
                b->step = (int)(s - code);
                place = place_in(b, s);
                if (place < 0)
                    return;
                next += s->x > 1;
            }
            union number *element = (union number *)array->data + place;
            if (s->op == DO_LOAD)
                copy_number(to, element);
            else
                copy_number(element, to);
            continue;
        }

        case DO_LOAD_TEXT:
            b->step = (int)(s - code);
            place = place_in(b, s);
            if (place < 0)
                return;
            next += s->x > 1;
            text = ((struct text **)b->arrays[s->a].data)[place];
            b->stack[b->top++] = hold(text);
            continue;
        case DO_STORE_TEXT: {
            b->step = (int)(s - code);
            place = place_in(b, s);
            if (place < 0)
                return;
            next += s->x > 1;
            struct text **element =
                (struct text **)b->arrays[s->a].data + place;
            release_text(b, *element);
            *element = b->stack[--b->top];
            continue;
        }
        case DO_PUSH:
            b->stack[b->top++] = hold(b->texts[s->a]);
            continue;
        case DO_SET:
            release_text(b, b->texts[s->a]);
            b->texts[s->a] = b->stack[--b->top];
            continue;
        case DO_DROP:
            release_text(b, b->stack[--b->top]);
            continue;

        case DO_RETURN:
        case DO_LEAVE:
            b->step = (int)(s - code);
            if (s->op == DO_RETURN && b->depth && !b->mistake.works &&
                b->calls[b->depth - 1].routine < 0) {
                next = code + b->calls[--b->depth].back;
                continue;
            }
            i = end_call(b, s);
            if (!i)
                return;
            next = code + i;
            continue;
        case DO_RESUME:
            b->step = (int)(s - code);
            if (!resume(b, s))
                return;
            next = code + b->step;
            continue;
        case DO_GOSUB:
            b->step = (int)(s - code);
            if (!go_down(b, -1, (int)(next - code), 0))
                return;
            next = code + s->c;
            continue;
        case DO_ON:
            i = whole_part(a);
            next += s->b;
            if (i < 1 || i > s->b)
                continue;
            b->step = (int)(s - code);
            if (s->x && !go_down(b, -1, (int)(next - code), 0))
                return;
            next = code + s[i].c;
            continue;
        case DO_CALL:
            /* For the way back as well. */
            left -= 20 + b->routines[s->a].number_count +
                    b->routines[s->a].text_count;
            b->step = (int)(s - code);
            if (!begin_call(b, s))
                return;
            next = code + b->routines[s->a].start;
            continue;

        default:
            /* What is slower is somewhere else. */
            b->step = (int)(s - code);
            i = s->op >= DO_WINDOW ? do_picture(b, s) :
                s->op >= DO_SOUND ? do_sound(b, s) :
                s->op >= DO_OPEN ? do_file(b, s) : do_function(b, s);
            if (b->state == BASIC_MISTAKE)
                return;
            next -= b->again;
            b->again = 0;
            left = i == PAUSED ? 0 : left - i;
        }
    }
    b->step = (int)(next - code);
}

/* ---- for the host ------------------------------------------------------- */

/* Is there a floating-point unit? The kernel asks the processor for the same
 * bit, and doesn't allow such calculations without it. */
static int can_calculate(void)
{
    unsigned eax = 1, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=d"(edx) : : "ebx", "ecx");
    return edx & 1;
}

struct basic *basic_new(const struct basic_host *host, const char *text,
                        int size)
{
    struct basic *b = malloc(sizeof(*b));
    if (!b)
        return 0;
    memset(b, 0, sizeof(*b));
    b->host = *host;
    if (!can_calculate()) {
        stop(b, 0, "BASIC needs a computer with a floating-point unit.");
        return b;
    }
    b->used = sizeof(*b);
    b->step = 1;                /* see compile() */
    b->width = BASIC_W;
    b->height = BASIC_H;
    b->color = b->pen = 1;
    b->tempo = 120;
    b->octave = b->length = 4;
    shuffle(b);
    compile(b, text, size);
    if (b->state != BASIC_MISTAKE)
        need_texts(b, b->text_need);
    return b;
}

int basic_run(struct basic *b, int steps)
{
    if (steps <= 0)
        return b->state;
    if (b->state == BASIC_WAITS) {
        if ((int)(b->host.ticks(b->host.data) - b->wake) < 0)
            return BASIC_WAITS;
        b->state = BASIC_RUNS;
        if (b->tune)
            play_on(b);
        else if (b->quiet_then)
            silence(b);
        b->quiet_then = 0;
    }
    if (b->state == BASIC_RUNS) {
        take_steps(b, steps);
        if (b->state == BASIC_MISTAKE)
            go_on(b);
    }
    if (b->state >= BASIC_ENDED)        /* perhaps in basic_answer already */
        silence(b);
    return b->state;
}

unsigned basic_wake(const struct basic *b)
{
    return b->wake;
}

int basic_pauses(const struct basic *b)
{
    return b->state == BASIC_WAITS && !b->tune && !b->quiet_then;
}

void basic_free(struct basic *b)
{
    if (!b)
        return;
    silence(b);
    give_all_memory(b);
    free(b);
}
