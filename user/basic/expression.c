#include "compile.h"

/*
 * Compiles expressions. The values that are there already and the operators
 * and brackets that wait for what follows are on two lists, so that no
 * function has to call itself.
 */

/* ---- names -------------------------------------------------------------- */

int room_for(struct compiler *c, void *list, int *room, int count,
             size_t each)
{
    if (count >= 0xFFFF)        /* a step has 16 bits for a place */
        return mistake(c, "this program is too long.");
    return grow_list(c->b, list, room, count, each) || give_up(c);
}

static unsigned hash_of(const struct compiler *c, const struct token *t)
{
    unsigned h = 0;
    if (t->kind == NUMBER)
        return (unsigned)t->number % 256;
    for (int i = 0; i < t->length; i++)
        h = h * 31 + ((unsigned char)c->text[t->start + i] | 0x20u);
    return h % 256;
}

static int is_same(const struct compiler *c, const struct symbol *s,
                   const struct token *t)
{
    if (t->kind == NUMBER)
        return !s->length && s->number == (int)t->number;
    if (s->length != t->length)
        return 0;
    for (int i = 0; i < t->length; i++)
        if (lower(c->text[s->start + i]) != lower(c->text[t->start + i]))
            return 0;
    return 1;
}

struct symbol *find_symbol(struct compiler *c, int kind, int scope,
                           const struct token *t)
{
    int i = c->hash[hash_of(c, t)];
    for (; i >= 0; i = c->symbols[i].next) {
        struct symbol *s = &c->symbols[i];
        if (s->kind == kind && s->scope == scope && is_same(c, s, t))
            return s;
    }
    return 0;
}

struct symbol *add_symbol(struct compiler *c, int kind, int scope, int index,
                          const struct token *t)
{
    if (!room_for(c, &c->symbols, &c->symbol_room, c->symbol_count,
                  sizeof(*c->symbols)))
        return 0;
    struct symbol *s = &c->symbols[c->symbol_count];
    int *first = &c->hash[hash_of(c, t)];
    s->start = t->start;
    s->length = (short)(t->kind == NUMBER ? 0 : t->length);
    s->number = t->kind == NUMBER ? (int)t->number : 0;
    s->next = *first;
    s->used = 0;
    s->scope = (short)scope;
    s->index = (unsigned short)index;
    s->kind = (unsigned char)kind;
    *first = c->symbol_count++;
    return s;
}

/* Is there one of this name with a $ behind it? That is easily forgotten. */
static int has_dollar(const struct compiler *c, const struct token *t)
{
    for (int i = 0; i < c->symbol_count; i++) {
        struct symbol s = c->symbols[i];
        if (s.kind != LABEL && s.length > 1 &&
            c->text[s.start + --s.length] == '$' && is_same(c, &s, t))
            return 1;
    }
    return 0;
}

int not_known(struct compiler *c, const struct token *t, const char *what)
{
    char text[NAME_SIZE];
    name_text(c, t->start, t->length, text);
    if (has_dollar(c, t))
        return mistake(c, "%s( isn't known, but %s$( is.", text, text);
    return mistake(c, "%s( isn't known: there is no DIM and no %s for it.",
                   text, what);
}

int type_of(const struct compiler *c, const struct token *t)
{
    return c->text[t->start + t->length - 1] == '$' ? TEXTS : NUMBERS;
}

int new_number(struct compiler *c)
{
    if (!room_for(c, &c->b->numbers, &c->number_room, c->number_count,
                  sizeof(*c->b->numbers)))
        return 0;
    set_whole(&c->b->numbers[c->number_count], 0);
    return c->number_count++;
}

int new_text_place(struct compiler *c)
{
    if (!room_for(c, &c->b->texts, &c->text_room, c->text_count,
                  sizeof(*c->b->texts)))
        return 0;
    c->b->texts[c->text_count] = 0;
    return c->text_count++;
}

int own_number(struct compiler *c)
{
    int at = new_number(c);
    if (c->scope && at &&
        room_for(c, &c->own_numbers, &c->own_number_room,
                 c->own_number_count, sizeof(*c->own_numbers)))
        c->own_numbers[c->own_number_count++] = (unsigned short)at;
    return at;
}

static int own_text(struct compiler *c)
{
    int at = new_text_place(c);
    if (at && room_for(c, &c->own_texts, &c->own_text_room,
                       c->own_text_count, sizeof(*c->own_texts)))
        c->own_texts[c->own_text_count++] = (unsigned short)at;
    return at;
}

int own_variable(struct compiler *c, const struct token *t)
{
    int at = type_of(c, t) == TEXTS ? own_text(c) : own_number(c);
    add_symbol(c, VARIABLE, c->scope, at, t);
    return at;
}

int variable(struct compiler *c, const struct token *t)
{
    struct symbol *s = c->scope ? find_symbol(c, VARIABLE, c->scope, t) : 0;
    if (s)
        return s->index;
    s = find_symbol(c, VARIABLE, 0, t);
    if (s) {
        s->used = (short)c->scope;
        return s->index;
    }
    int at = type_of(c, t) == TEXTS ? new_text_place(c) : new_number(c);
    s = add_symbol(c, VARIABLE, 0, at, t);
    if (s)
        s->used = (short)c->scope;
    return at;
}

int constant(struct compiler *c, double v)
{
    union number n;
    set_number(&n, v);
    unsigned short *kept = &c->constants[((unsigned)n.w.i ^ n.w.tag >> 8) %
                                         256];
    const union number *old = &c->b->numbers[*kept];
    if (*kept && old->w.i == n.w.i && old->w.tag == n.w.tag)
        return *kept;
    int at = new_number(c);
    if (at) {
        copy_number(&c->b->numbers[at], &n);
        *kept = (unsigned short)at;
    }
    return at;
}

int text_constant(struct compiler *c)
{
    const char *from = c->text + c->now.start + 1;
    int n = c->now.length - 2;
    if (n <= 0)                 /* or there was a mistake */
        return 0;
    if (n > TEXT_MOST)
        return mistake(c, "a text can't have more than %d bytes.", TEXT_MOST);
    struct text *t = new_text(c->b, n);
    if (!t)
        return give_up(c);
    t->bytes = unquote(t->s, from, n);
    t->s[t->bytes] = '\0';
    set_chars(t);
    int at = new_text_place(c);
    if (at)
        c->b->texts[at] = t;
    return at;
}

/* ---- steps and values --------------------------------------------------- */

int emit(struct compiler *c, enum op op, int x, int a, int b, int to)
{
    if (!room_for(c, &c->b->code, &c->code_room, c->code_count,
                  sizeof(*c->b->code)))
        return 0;
    struct step *s = &c->b->code[c->code_count];
    s->op = (unsigned char)op;
    s->x = (unsigned char)x;
    s->a = (unsigned short)a;
    s->b = (unsigned short)b;
    s->c = (unsigned short)to;
    return c->code_count++;
}

/* Where the value of this number goes, if it isn't a variable. */
int between(struct compiler *c, int i)
{
    if (i > MOST_VALUES)
        return mistake(c, "this is nested too deeply.");
    if (!c->between[i])
        c->between[i] = (unsigned short)own_number(c);
    return c->between[i];
}

static void push(struct compiler *c, int type, int origin, int at)
{
    if (c->value_count == MOST_VALUES) {
        mistake(c, "this is nested too deeply.");
        return;
    }
    struct value *v = &c->values[c->value_count++];
    v->type = (unsigned char)type;
    v->origin = (unsigned char)origin;
    v->at = (unsigned short)at;
    if (type == TEXTS && ++c->text_values > c->text_need)
        c->text_need = c->text_values;
}

int push_number(struct compiler *c, enum op op, int x, int a, int b)
{
    int at = between(c, c->value_count), step = emit(c, op, x, a, b, at);
    push(c, NUMBERS, BETWEEN, at);
    return step;
}

void keep_values(struct compiler *c, int count)
{
    for (int i = 0; i < count && i < c->value_count; i++) {
        struct value *v = &c->values[i];
        if (v->type == NUMBERS && v->origin == A_VARIABLE) {
            int to = between(c, i);
            emit(c, DO_COPY, 0, v->at, 0, to);
            v->at = (unsigned short)to;
            v->origin = BETWEEN;
        }
    }
}

void push_constant(struct compiler *c, double v)
{
    push(c, NUMBERS, A_CONSTANT, constant(c, v));
}

void push_text(struct compiler *c)
{
    push(c, TEXTS, BETWEEN, 0);
}

/* This number can't be here, but only a text. If it is a variable, there may be
 * quotes missing, or a $. */
static void no_text(struct compiler *c, const struct value *v,
                    const char *otherwise)
{
    char text[NAME_SIZE];
    for (int i = 0; i < c->symbol_count && v->origin == A_VARIABLE; i++) {
        const struct symbol *s = &c->symbols[i];
        struct token t = { NAME, s->start, s->length, 0, 0 };
        if (s->kind != VARIABLE || s->index != v->at || type_of(c, &t) == TEXTS)
            continue;
        name_text(c, t.start, t.length, text);
        if (has_dollar(c, &t))
            mistake(c, "%s is for a number, and %s$ is for a text.", text,
                    text);
        else
            mistake(c, "%s is for a number. For a text, write \"%s\" or "
                       "STR$(%s).", text, text, text);
    }
    mistake(c, "%s", otherwise);
}

static void wrong_type(struct compiler *c, const struct value *v)
{
    if (v->type == TEXTS)
        mistake(c, "a text can't be used as a number: VAL makes a number of "
                   "it.");
    else
        no_text(c, v, "a number can't be used as a text: STR$ makes a text "
                      "of it.");
}

struct value take_value(struct compiler *c, int type)
{
    static const struct value none;
    if (!c->value_count)
        return none;
    struct value v = c->values[--c->value_count];
    if (v.type == TEXTS)
        c->text_values--;
    if (v.type != type)
        wrong_type(c, &v);
    return v;
}

/* ---- words, arrays and routines ----------------------------------------- */

static void need(struct compiler *c, int type, int i)
{
    if (c->values[i].type != type)
        wrong_type(c, &c->values[i]);
}

int show_use(struct compiler *c, const char *name, const char *form)
{
    return mistake(c, "%s is written like this: %s", name, form);
}

int show_form(struct compiler *c, const struct word *w)
{
    return show_use(c, w->name, w->form);
}

static void forget_values(struct compiler *c, int base)
{
    while (c->value_count > base)
        if (c->values[--c->value_count].type == TEXTS)
            c->text_values--;
}

/* What is used for a number that is missing. */
static int usual(enum op op)
{
    return op == DO_MID ? TEXT_MOST : op == DO_INSTR;
}

void finish_word(struct compiler *c, const struct word *w, int base)
{
    int given = c->value_count - base, numbers[4], count = 0;
    const struct value *v = &c->values[base];
    const char *args = w->args;
    if (w->in_window && !c->b->host.draw) {
        mistake(c, "%s works only in a window.", w->name);
        return;
    }
    if (w->op == DO_INSTR && given > 2)
        args = "ntt";

    for (int i = 0; i < given; i++) {
        args += *args == '|';
        if (!*args) {
            if (*w->args)
                mistake(c, "this is too much for %s: %s", w->name, w->form);
            else
                mistake(c, "%s doesn't take any values.", w->name);
            return;
        }
        if (*args == '+')
            args--;
        /* The order may be wrong. But a name is a text without its quotes.
         * And EOF has the number of a file, not its name. */
        int type = *args == 't' ? TEXTS : *args == 'n' ? NUMBERS : v[i].type;
        if (v[i].type != type && v[i].origin != A_VARIABLE &&
            (w->kind == AN_ACTION || w->args[1] || w->op == DO_EOF))
            show_form(c, w);
        need(c, type, base + i);
        if (v[i].type == NUMBERS && count < 4)
            numbers[count++] = v[i].at;
        args++;
    }
    if (*args && *args != '|' && *args != '+') {
        mistake(c, "something is missing: %s", w->form);
        return;
    }
    if (w->op == DO_MORE) {
        push_constant(c, *w->name == 'P' ? M_PI : *w->name == 'T' ? -1 : 0);
        return;
    }
    /* RND(1) is RND, as in old programs. But RND(n) is a whole number, also
     * when n happens to be 1. */
    if (w->op == DO_RND && given && v->origin == A_CONSTANT &&
        whole_part(&c->b->numbers[v->at]) <= 1)
        given = 0;
    if (w->op == DO_MIN || w->op == DO_MAX) {
        int to = between(c, base), a = v[0].at;
        for (int i = 1; i < given; i++, a = to)
            emit(c, w->op, 0, a, v[i].at, to);
        forget_values(c, base);
        push(c, NUMBERS, BETWEEN, to);
        return;
    }
    if (w->op == DO_STRING && count == 2) {     /* the letter's number */
        emit(c, DO_CHR, 0, numbers[1], 0, 0);
        push_text(c);
        count = 1;
    }

    forget_values(c, base);
    int missing = constant(c, usual(w->op));
    int more = count > 2 || w->op == DO_TEXT;   /* the font is the third */
    while (count < 4)
        numbers[count++] = missing;
    if (w->kind == AN_ACTION) {
        emit(c, w->op, given, numbers[0], numbers[1], 0);
    } else if (w->name[strlen(w->name) - 1] == '$') {
        emit(c, w->op, given, numbers[0], numbers[1], 0);
        push_text(c);
    } else {
        push_number(c, w->op, given, numbers[0], numbers[1]);
    }
    if (more)
        emit(c, DO_MORE, 0, numbers[2], numbers[3], 0);
}

void emit_index(struct compiler *c, enum op op, int array, int base,
                int number)
{
    int given = c->b->arrays[array].dimensions, at[3] = { 0, 0, 0 };
    for (int i = 0; i < given; i++)
        at[i] = c->values[base + i].at;
    emit(c, op, given, array, at[0], number);
    if (given > 1)
        emit(c, DO_MORE, 0, at[1], at[2], 0);
}

void finish_index(struct compiler *c, enum op op, int array, int base,
                  int number)
{
    const struct array *a = &c->b->arrays[array];
    int given = c->value_count - base;
    if (given != a->dimensions) {
        mistake(c, "%s has %d index%s in its DIM, not %d.",
                c->b->names + a->name, a->dimensions,
                a->dimensions == 1 ? "" : "es", given);
        return;
    }
    for (int i = 0; i < given; i++)
        need(c, NUMBERS, base + i);
    int to = op == DO_LOAD ? between(c, base) : number;
    emit_index(c, op, array, base, to);
    forget_values(c, base);
    if (op == DO_LOAD)
        push(c, NUMBERS, BETWEEN, to);
    else if (op == DO_LOAD_TEXT)
        push_text(c);
}

void finish_call(struct compiler *c, int routine, int base)
{
    const struct routine *r = &c->b->routines[routine];
    int given = c->value_count - base, wanted = r->number_args + r->text_args;
    const char *name = c->b->names + r->name;
    if (given != wanted) {
        if (wanted)
            mistake(c, "%s needs %d value%s, not %d.", name, wanted,
                    wanted == 1 ? "" : "s", given);
        else
            mistake(c, "%s doesn't take any values.", name);
        return;
    }

    /* The routine may change a variable whose value belongs to this
     * expression and hasn't been used yet. */
    keep_values(c, base);

    emit(c, DO_CALL, 0, routine, 0, between(c, base));
    int more[3] = { 0, 0, 0 }, count = 0;
    for (int i = 0; i < given; i++) {
        need(c, r->types >> i & 1 ? TEXTS : NUMBERS, base + i);
        if (c->values[base + i].type == TEXTS)
            continue;
        more[count++ % 3] = c->values[base + i].at;
        if (count % 3 == 0)
            emit(c, DO_MORE, 0, more[0], more[1], more[2]);
    }
    if (count % 3)
        emit(c, DO_MORE, 0, more[0], more[1], more[2]);
    forget_values(c, base);
    if (r->gives == TEXTS)
        push_text(c);
    else if (r->gives == NUMBERS)
        push(c, NUMBERS, BETWEEN, between(c, base));
}

/* ---- expressions -------------------------------------------------------- */

/* What waits is an operator, by its step, or one of these. */
enum { BRACKET = OPS, OF_WORD, OF_ARRAY, OF_ROUTINE };

static int level_of(int op)
{
    switch (op) {
    case DO_POWER:        return 12;
    case DO_NEGATE:       return 11;
    case DO_MULTIPLY:
    case DO_DIVIDE:       return 10;
    case DO_WHOLE_DIVIDE: return 9;
    case DO_MOD:          return 8;
    case DO_ADD:
    case DO_SUBTRACT:     return 7;
    case DO_NOT:          return 5;
    case DO_AND:          return 4;
    case DO_OR:           return 3;
    case DO_XOR:          return 2;
    }
    return op < BRACKET ? 6 : 0;        /* the rest compares */
}

/* The operator between two values that comes next, or 0. */
static int operator_here(const struct compiler *c)
{
    switch (c->now.kind) {
    case '^':        return DO_POWER;
    case '*':        return DO_MULTIPLY;
    case '/':        return DO_DIVIDE;
    case '\\':       return DO_WHOLE_DIVIDE;
    case '+':        return DO_ADD;
    case '-':        return DO_SUBTRACT;
    case '=':        return DO_EQUAL;
    case NOT_EQUAL:  return DO_NOT_EQUAL;
    case '<':        return DO_LESS;
    case '>':        return DO_MORE_THAN;
    case LESS_EQUAL: return DO_NOT_MORE;
    case MORE_EQUAL: return DO_NOT_LESS;
    }
    return is_word(c, MOD) ? DO_MOD : is_word(c, AND) ? DO_AND :
           is_word(c, OR) ? DO_OR : is_word(c, XOR) ? DO_XOR : 0;
}

/* Compile the operator that came last. */
static void reduce(struct compiler *c)
{
    int op = c->waiting[--c->waiting_count].kind;
    int type = c->value_count ? c->values[c->value_count - 1].type : 0;
    if (op == DO_NEGATE || op == DO_NOT) {
        struct value v = take_value(c, NUMBERS);
        if (op == DO_NEGATE && v.origin == A_CONSTANT)
            push_constant(c, -value_of(&c->b->numbers[v.at]));
        else
            push_number(c, op, 0, v.at, 0);
        return;
    }

    int compares = level_of(op) == 6;
    if ((op == DO_ADD || compares) && c->value_count > 1 &&
        c->values[c->value_count - 2].type != type) {
        no_text(c, &c->values[c->value_count - (type == TEXTS ? 2 : 1)],
                compares ? "a text and a number can't be compared: VAL makes "
                           "a number of a text."
                         : "a text and a number can't be added: STR$ makes a "
                           "text of a number.");
    } else if ((op == DO_ADD || compares) && type == TEXTS) {
        take_value(c, TEXTS);
        take_value(c, TEXTS);
        if (compares) {
            push_number(c, DO_COMPARE, op, 0, 0);
        } else {
            emit(c, DO_JOIN, 0, 0, 0, 0);
            push_text(c);
        }
    } else {
        struct value b = take_value(c, NUMBERS), a = take_value(c, NUMBERS);
        push_number(c, op, 0, a.at, b.at);
    }
}

static void wait_with(struct compiler *c, int kind, const struct word *word,
                      int index)
{
    if (c->waiting_count == MOST_VALUES) {
        mistake(c, "this is nested too deeply.");
        return;
    }
    c->waiting[c->waiting_count++] = (struct waiting){
        kind, word, index, c->value_count
    };
}

int close_bracket(struct compiler *c)
{
    if (accept(c, ')'))
        return 1;
    return is_strange(c) ? out_of_place(c) :
                           mistake(c, "a ) is missing here.");
}

/* The bracket that came last is closed. */
static void finish(struct compiler *c)
{
    if (!c->waiting_count)
        return;
    const struct waiting *w = &c->waiting[--c->waiting_count];
    if (w->kind == OF_WORD)
        finish_word(c, w->word, w->base);
    else if (w->kind == OF_ARRAY)
        finish_index(c, c->b->arrays[w->index].is_text ? DO_LOAD_TEXT :
                     DO_LOAD, w->index, w->base, 0);
    else if (w->kind == OF_ROUTINE)
        finish_call(c, w->index, w->base);
}

/* The bracket behind a name opens. 1 if it is closed at once. */
static int open_bracket(struct compiler *c, int kind, const struct word *word,
                int index)
{
    next_token(c);
    next_token(c);
    if (word && word->op == DO_EOF)
        accept(c, '#');
    wait_with(c, kind, word, index);
    if (!accept(c, ')'))
        return 0;
    finish(c);
    return 1;
}

int is_variable(struct compiler *c, const struct token *t)
{
    return find_symbol(c, VARIABLE, 0, t) ||
           (c->scope && find_symbol(c, VARIABLE, c->scope, t));
}

/* A variable, an array or a function. As operand(). */
static int named(struct compiler *c)
{
    struct token t = c->now;
    const struct word *w = t.word;
    int bracket = peek(c) == '(';
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &t);

    if (s) {
        const struct routine *r = &c->b->routines[s->index];
        if (!r->gives)
            return mistake(c, "%s is a SUB, which gives no value.",
                           c->b->names + r->name);
        if (bracket)
            return open_bracket(c, OF_ROUTINE, 0, s->index);
        next_token(c);
        finish_call(c, s->index, c->value_count);
        return 1;
    }
    s = bracket ? find_symbol(c, ARRAY, 0, &t) : 0;
    if (s)
        return open_bracket(c, OF_ARRAY, 0, s->index);

    /* A word of BASIC, or of others, may be the name of a variable here. */
    int own = is_variable(c, &t);
    if (!w && (bracket || !own) && absent(c, &t))
        return not_here(c, &t);
    if (!w && bracket)
        return not_known(c, &t, "FUNCTION");
    if (!w || (own && !bracket)) {
        int at = variable(c, &t);
        next_token(c);
        if (type_of(c, &t) == TEXTS) {
            emit(c, DO_PUSH, 0, at, 0, 0);
            push_text(c);
        } else {
            push(c, NUMBERS, A_VARIABLE, at);
        }
        return 1;
    }

    if (w->kind == INPUT)       /* n$ = INPUT("Your name? ") */
        return show_use(c, "INPUT", INPUT_FORM);
    if (w->kind != A_FUNCTION)
        return out_of_place(c);
    if (bracket)
        return open_bracket(c, OF_WORD, w, 0);
    if (*w->args && *w->args != '|')
        return mistake(c, "%s needs a bracket: %s", w->name, w->form);
    next_token(c);
    finish_word(c, w, c->value_count);
    return 1;
}

/* Something that has a value, or what can be in front of it. Returns 0 if the
 * value is still to come, or if there is a mistake. */
static int operand(struct compiler *c)
{
    int at;
    switch (c->now.kind) {
    case NUMBER:
        push_constant(c, c->now.number);
        next_token(c);
        return 1;
    case TEXT:
        at = text_constant(c);
        next_token(c);
        emit(c, DO_PUSH, 0, at, 0, 0);
        push_text(c);
        return 1;
    case '(':
        wait_with(c, BRACKET, 0, 0);
        next_token(c);
        return 0;
    case '-':
        wait_with(c, DO_NEGATE, 0, 0);
        next_token(c);
        return 0;
    case '+':
        next_token(c);
        return 0;
    case NAME:
        return named(c);
    case WORD:
        if (!is_word(c, NOT))
            return named(c);
        wait_with(c, DO_NOT, 0, 0);
        next_token(c);
        return 0;
    }
    return out_of_place(c);
}

int expression(struct compiler *c)
{
    c->waiting_count = 0;
    for (;;) {
        while (!operand(c))
            if (c->gave_up)
                return 0;
        /* What comes behind a value? */
        for (;;) {
            int op = operator_here(c), level = op ? level_of(op) : 1;
            while (c->waiting_count &&
                   level_of(c->waiting[c->waiting_count - 1].kind) >= level)
                reduce(c);
            if (c->gave_up)
                return 0;
            if (op) {
                wait_with(c, op, 0, 0);
                next_token(c);
                break;
            }
            if (!c->waiting_count)
                return 1;
            if (c->waiting[c->waiting_count - 1].kind != BRACKET &&
                accept(c, ','))
                break;
            /* LINE (0, 0)-(9, 9) is how others write it. */
            if (c->now.kind == ',' && c->action)
                return show_form(c, c->action);
            if (!close_bracket(c))
                return 0;
            finish(c);
        }
    }
}

int number_expression(struct compiler *c)
{
    if (expression(c))
        need(c, NUMBERS, c->value_count - 1);
    return !c->gave_up;
}
