#include "compile.h"

/* Compiles the statements, one after another. */

/* ---- jumps -------------------------------------------------------------- */

/* Jumps to a place that isn't known yet hang together: each has in c where
 * the one before it is, and 0 is the last. Returns the new one. */
static int jump(struct compiler *c, enum op op, int a, int others)
{
    return emit(c, op, 0, a, 0, others);
}

/* Now it is known. */
static void lead(struct compiler *c, int jumps, int to)
{
    while (jumps && !c->gave_up) {
        struct step *s = &c->b->code[jumps];
        jumps = s->c;
        s->c = (unsigned short)to;
    }
}

/* Jump if the last value is true, or if it isn't. */
static int jump_if(struct compiler *c, int is_true, int others)
{
    struct value v = take_value(c, NUMBERS);
    struct step *last = &c->b->code[c->code_count - 1];
    if (v.origin == BETWEEN && last->op >= DO_EQUAL &&
        last->op <= DO_NOT_MORE && last->c == v.at) {
        /* One step can do both. */
        int which = (last->op - DO_EQUAL) ^ is_true;
        last->op = (unsigned char)(DO_UNLESS_EQUAL + which);
        last->c = (unsigned short)others;
        return c->code_count - 1;
    }
    return jump(c, is_true ? DO_JUMP_IF : DO_JUMP_UNLESS, v.at, others);
}

/* ---- for RESUME --------------------------------------------------------- */

/* If the program handles mistakes itself, it has to know where each statement
 * begins, and what comes behind it. */
static void new_statement(struct compiler *c)
{
    struct basic *b = c->b;
    if (!c->catches)
        return;
    if (c->statement)
        b->statements[c->statement - 1].behind = (unsigned short)c->code_count;
    c->statement = 0;
    /* One without a step of its own can't go wrong. */
    if (b->statement_count &&
        b->statements[b->statement_count - 1].start == c->code_count)
        b->statement_count--;
    if (room_for(c, &b->statements, &c->statement_room, b->statement_count,
                 sizeof(*b->statements))) {
        b->statements[b->statement_count++] = (struct statement){
            (unsigned short)c->code_count, 0
        };
        c->statement = b->statement_count;
    }
}

/* What is wrong in the head of a loop or of an IF leaves out all of it: nobody
 * knows whether what is inside should be done. */
static void whole_block(struct compiler *c, struct block *k)
{
    if (!c->statement)
        return;
    c->b->statements[c->statement - 1].behind = (unsigned short)k->heads;
    k->heads = c->statement;
    c->statement = 0;
}

/* END: there is nothing behind it. If a file couldn't be saved, RESUME NEXT
 * leads there once more: see close_file(). */
static void last_statement(struct compiler *c)
{
    int step = emit(c, DO_END, 0, 0, 0, 0);
    if (c->statement)
        c->b->statements[c->statement - 1].behind = (unsigned short)step;
    c->statement = 0;
}

/* What is in between in an expression that waits for a routine is in these
 * places, and a handler needs them, too. */
static void note_between(struct compiler *c, struct places *p)
{
    p->first = c->slot_count;
    for (int i = 0; i <= MOST_VALUES && c->catches; i++)
        if (c->between[i] &&
            room_for(c, &c->b->slots, &c->slot_room, c->slot_count,
                     sizeof(*c->b->slots)))
            c->b->slots[c->slot_count++] = c->between[i];
    p->count = c->slot_count - p->first;
}

/* ---- labels ------------------------------------------------------------- */

static int check_number(struct compiler *c)
{
    char text[NAME_SIZE];
    double n = c->now.number;
    if (c->now.kind == NUMBER && (n > 1e9 || n != floor(n)))
        return mistake(c, "%s can't be the number of a line.",
                       name_text(c, c->now.start, c->now.length, text));
    return !c->gave_up;
}

static void new_label(struct compiler *c)
{
    char text[NAME_SIZE];
    if (!check_number(c))
        return;
    const struct symbol *old = find_symbol(c, LABEL, c->scope, &c->now);
    if (old) {
        mistake(c, "there is a %s %s already, in line %d.",
                old->length ? "label" : "line",
                name_text(c, c->now.start, c->now.length, text),
                c->labels[old->index].line);
        return;
    }
    if (!room_for(c, &c->labels, &c->label_room, c->label_count,
                  sizeof(*c->labels)))
        return;
    c->labels[c->label_count] = (struct label){
        c->code_count, c->b->item_count, c->line
    };
    add_symbol(c, LABEL, c->scope, c->label_count++, &c->now);
}

/* This step needs to know where the label is that comes next. */
static void refer(struct compiler *c, int step)
{
    if (c->now.kind != NUMBER && c->now.kind != NAME && c->now.kind != WORD) {
        out_of_place(c);
        return;
    }
    if (!check_number(c) ||
        !room_for(c, &c->references, &c->reference_room, c->reference_count,
                  sizeof(*c->references)))
        return;
    struct reference *r = &c->references[c->reference_count++];
    r->step = step;
    r->start = c->now.start;
    r->length = (short)(c->now.kind == NUMBER ? 0 : c->now.length);
    r->number = c->now.kind == NUMBER ? (int)c->now.number : 0;
    r->line = c->line;
    r->scope = (short)c->scope;
    next_token(c);
}

/* Is this a label in any routine but the one with this scope? */
static struct symbol *find_elsewhere(struct compiler *c, int scope,
                                     const struct token *t)
{
    struct symbol *s = 0;
    for (int i = 0; i <= c->routine_count && !s; i++)
        if (i != scope)
            s = find_symbol(c, LABEL, i, t);
    return s;
}

static void find_labels(struct compiler *c)
{
    char text[NAME_SIZE];
    for (int i = 0; i < c->reference_count && !c->gave_up; i++) {
        const struct reference *r = &c->references[i];
        struct step *s = &c->b->code[r->step];
        struct token t = { r->length ? NAME : NUMBER, r->start, r->length, 0,
                           r->number };
        const struct symbol *found = find_symbol(c, LABEL, r->scope, &t);
        c->line = r->line;
        /* DATA is for everybody, and so is a handler outside of routines. */
        if (!found && (s->op == DO_RESTORE || s->op == DO_CATCH))
            found = find_symbol(c, LABEL, 0, &t);
        if (found && s->op == DO_CATCH)
            s->a = (unsigned short)found->scope;
        if (found && s->op == DO_RESTORE)
            s->a = (unsigned short)c->labels[found->index].item;
        else if (found)
            s->c = (unsigned short)c->labels[found->index].start;
        else if (find_elsewhere(c, r->scope, &t))
            mistake(c, "this can't lead into a SUB or FUNCTION, or out of "
                       "one.");
        else if (r->length)
            mistake(c, "there is no label %s.",
                    name_text(c, r->start, r->length, text));
        else
            mistake(c, "there is no line with the number %d.", r->number);
    }
}

/* ---- the end of a statement --------------------------------------------- */

static int at_end(const struct compiler *c)
{
    return c->now.kind == LINE_END || c->now.kind == THE_END ||
           c->now.kind == ':' || is_word(c, ELSE);
}

/* GOTO or GOSUB, also in two words. */
static int is_jump(struct compiler *c)
{
    if (accept_word(c, GO)) {
        if (is_word(c, TO))
            return GOTO;
        if (!is_word(c, SUB))
            out_of_place(c);
        return GOSUB;
    }
    return is_word(c, GOTO) ? GOTO : is_word(c, GOSUB) ? GOSUB : 0;
}

/* THEN 100 or ELSE 100, or a statement. */
static void line_or_statement(struct compiler *c)
{
    if (c->now.kind == NUMBER)
        refer(c, emit(c, DO_JUMP, 0, 0, 0, 0));
    else
        c->goes_on = 1;
}

/* ---- blocks ------------------------------------------------------------- */

static const char *begin_of(const struct block *k)
{
    return k->kind == FOR ? "FOR" : k->kind == WHILE ? "WHILE" :
           k->kind == DO ? "DO" : "IF";
}

static const char *end_of(int kind)
{
    return kind == FOR ? "NEXT" : kind == WHILE ? "WEND" :
           kind == DO ? "LOOP" : "END IF";
}

static struct block *new_block(struct compiler *c, int kind)
{
    if (c->block_count == MOST_BLOCKS) {
        mistake(c, "this is nested too deeply.");
        c->block_count = 0;
    }
    struct block *k = &c->blocks[c->block_count++];
    memset(k, 0, sizeof(*k));
    k->kind = kind;
    k->line = c->line;
    k->again = c->code_count;
    return k;
}

static void end_block(struct compiler *c, int leave)
{
    struct block *k = &c->blocks[--c->block_count];
    lead(c, k->skip, c->code_count);
    lead(c, k->leave, leave);
    while (k->heads && !c->gave_up) {
        struct statement *s = &c->b->statements[k->heads - 1];
        k->heads = s->behind;
        s->behind = (unsigned short)leave;
    }
}

/* A FOR whose only NEXT is behind a THEN may go without another one, as in
 * FOR i = 1 TO 9: IF a(i) THEN NEXT: PRINT "all of them". */
static void end_finished(struct compiler *c)
{
    while (c->block_count && c->blocks[c->block_count - 1].after)
        end_block(c, c->blocks[c->block_count - 1].after);
}

/* All that has begun must end. */
static void no_blocks(struct compiler *c)
{
    end_finished(c);
    if (c->block_count && !c->gave_up) {
        const struct block *k = &c->blocks[c->block_count - 1];
        c->line = k->line;
        mistake(c, "this %s has no %s.", begin_of(k), end_of(k->kind));
    }
}

/* The block that ends here. Null if it is another one. */
static struct block *ending(struct compiler *c, int kind, const char *what)
{
    if (kind != FOR)
        end_finished(c);
    int i = c->block_count - 1, open = i;
    if (i >= 0 && c->blocks[i].kind == kind)
        return &c->blocks[i];
    while (i >= 0 && c->blocks[i].kind != kind)
        i--;
    int in_line = open >= 0 && c->blocks[open].kind == THEN;
    while (open >= 0 && c->blocks[open].kind == THEN)
        open--;

    const struct block *k = &c->blocks[max(open, 0)];
    const struct block missing = { .kind = kind };
    if (kind == IF && c->over && (i < 0 || in_line))
        mistake(c, "there is no IF for this %s: that in line %d is over with "
                   "its line. For several lines, write nothing behind THEN.",
                what, c->over);
    else if (i >= 0 && i == open)
        mistake(c, "%s can't be behind THEN.", what);
    else if (i >= 0)
        mistake(c, "the %s in line %d has no %s yet.", begin_of(k), k->line,
                end_of(k->kind));
    else if (open >= 0 && !is_word(c, ELSE) && !is_word(c, ELSEIF))
        mistake(c, "the %s in line %d ends with %s, not with %s.",
                begin_of(k), k->line, end_of(k->kind), what);
    else
        mistake(c, "there is no %s for this %s.", begin_of(&missing), what);
    return 0;
}

/* The IFs of one line end with it. */
static void end_line(struct compiler *c)
{
    while (c->block_count && !c->gave_up) {
        const struct block *k = &c->blocks[c->block_count - 1];
        int inside = 0;         /* is there such an IF? */
        for (int i = 0; i < c->block_count; i++)
            inside |= c->blocks[i].kind == THEN;
        if (!inside)
            return;
        if (k->kind == THEN || k->after)
            end_block(c, k->after ? k->after : c->code_count);
        else
            mistake(c, "this %s has no %s in the same line.", begin_of(k),
                    end_of(k->kind));
    }
}

/* ---- IF ----------------------------------------------------------------- */

/* The condition and THEN. Returns the jump to what comes if it isn't so. */
static int condition(struct compiler *c, const char *what)
{
    next_token(c);
    number_expression(c);
    int skip = jump_if(c, 0, 0);
    if (accept_word(c, THEN) || is_word(c, GOTO) || is_word(c, GO))
        return skip;
    if (is_strange(c))
        out_of_place(c);
    else
        mistake(c, "there is no THEN for this %s.", what);
    return skip;
}

static void if_statement(struct compiler *c)
{
    int after_else = c->else_if, line = c->line;
    c->else_if = 0;
    int skip = condition(c, "IF");
    struct block *k;
    if (c->now.kind != LINE_END && c->now.kind != THE_END) {
        k = new_block(c, THEN);
        c->over = line;
        line_or_statement(c);
    } else if (after_else) {
        /* ELSE IF is ELSEIF, and doesn't need an END IF of its own. */
        k = &c->blocks[c->block_count - 1];
        k->had_else = 0;
    } else {
        k = new_block(c, IF);
        k->line = line;
    }
    k->skip = skip;
    whole_block(c, k);
}

/* What comes after THEN or before this ends here. */
static void skip_the_rest(struct compiler *c, struct block *k)
{
    k->leave = jump(c, DO_JUMP, 0, k->leave);
    lead(c, k->skip, c->code_count);
    k->skip = 0;
}

static void elseif_statement(struct compiler *c)
{
    struct block *k = ending(c, IF, "ELSEIF");
    if (k && k->had_else)
        mistake(c, "this ELSEIF comes behind the ELSE of its IF.");
    if (c->gave_up)
        return;
    skip_the_rest(c, k);
    new_statement(c);           /* the condition alone */
    k->skip = condition(c, "ELSEIF");
    whole_block(c, k);
    if (c->now.kind != LINE_END && c->now.kind != THE_END)
        line_or_statement(c);
}

static void else_statement(struct compiler *c)
{
    /* With several IFs in a line it belongs to the last one that hasn't
     * got any. */
    end_finished(c);
    while (c->block_count && c->blocks[c->block_count - 1].kind == THEN &&
           c->blocks[c->block_count - 1].had_else)
        end_block(c, c->code_count);

    struct block *k = c->block_count ? &c->blocks[c->block_count - 1] : 0;
    if (!k || k->kind != THEN)
        k = ending(c, IF, "ELSE");
    if (k && k->had_else)
        mistake(c, "the IF in line %d has an ELSE already.", k->line);
    if (c->gave_up)
        return;
    skip_the_rest(c, k);
    k->had_else = 1;
    next_token(c);
    c->else_if = k->kind == IF && is_word(c, IF);
    line_or_statement(c);
}

/* ---- variables ---------------------------------------------------------- */

/* Something that can get a value. */
struct target {
    int type, at;
    int array;                  /* or -1 */
    int base;                   /* its indexes are the values from here on */
};

static int is_name(struct compiler *c)
{
    char text[NAME_SIZE];
    if (c->now.kind == NAME ||
        (c->now.kind == WORD && c->now.word->kind <= AN_ACTION))
        return 1;
    if (c->now.kind == WORD)
        return mistake(c, "%s is a word of BASIC and can't be a name.",
                       name_text(c, c->now.start, c->now.length, text));
    return out_of_place(c);
}

/* The indexes behind the name of an array. */
static void indexes(struct compiler *c)
{
    next_token(c);
    do
        next_token(c);
    while (number_expression(c) && c->now.kind == ',');
    close_bracket(c);
}

static struct target get_target(struct compiler *c)
{
    struct target t = { NUMBERS, 0, -1, c->value_count };
    char text[NAME_SIZE];
    if (!is_name(c))
        return t;
    struct token name = c->now;
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &name);
    t.type = type_of(c, &name);
    name_text(c, name.start, name.length, text);
    if (peek(c) == '(') {
        s = find_symbol(c, ARRAY, 0, &name);
        if (!s) {
            mistake(c, "there is no DIM for %s.", text);
            return t;
        }
        t.array = s->index;
        indexes(c);
    } else if (s) {
        mistake(c, c->b->routines[s->index].gives ?
                "%s is a FUNCTION: RETURN gives its value." :
                "%s is a SUB and can't have a value.", text);
    } else {
        t.at = variable(c, &name);
        next_token(c);
    }
    return t;
}

/* The last value goes there. */
static void store(struct compiler *c, const struct target *t)
{
    struct value v = take_value(c, t->type);
    if (t->array >= 0) {
        finish_index(c, t->type == TEXTS ? DO_STORE_TEXT : DO_STORE,
                     t->array, t->base, v.at);
        return;
    }
    if (t->type == TEXTS) {
        emit(c, DO_SET, 0, t->at, 0, 0);
        return;
    }
    /* If it was worked out by the last step, that can do it. */
    struct step *last = &c->b->code[c->code_count - 1];
    while (last->op == DO_MORE)
        last--;
    if (v.origin == BETWEEN && last->c == v.at)
        last->c = (unsigned short)t->at;
    else
        emit(c, DO_COPY, 0, v.at, 0, t->at);
}

/* Most languages do without the $, so many people forget it. */
static void no_dollar(struct compiler *c, const struct token *name)
{
    char text[NAME_SIZE];
    name_text(c, name->start, name->length, text);
    mistake(c, "%s is for a number. The name for a text ends with $: %s$",
            text, text);
}

static void assign(struct compiler *c)
{
    struct token name = c->now;
    struct target t = get_target(c);
    if (!c->gave_up && !accept(c, '=')) {
        out_of_place(c);
        return;
    }
    expression(c);
    if (t.type == NUMBERS && c->value_count &&
        c->values[c->value_count - 1].type == TEXTS)
        no_dollar(c, &name);
    store(c, &t);
}

static void swap(struct compiler *c)
{
    next_token(c);
    struct target t[2] = { get_target(c) };
    if (!c->gave_up && !accept(c, ','))
        out_of_place(c);
    t[1] = get_target(c);
    if (t[0].type != t[1].type)
        mistake(c, "a text can't be swapped with a number.");
    if (c->gave_up)
        return;

    int is_text = t[0].type == TEXTS, at[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        if (!is_text)
            at[i] = between(c, c->value_count + i);
        if (t[i].array >= 0)
            emit_index(c, is_text ? DO_LOAD_TEXT : DO_LOAD, t[i].array,
                       t[i].base, at[i]);
        else
            emit(c, is_text ? DO_PUSH : DO_COPY, 0, t[i].at, 0, at[i]);
    }
    /* Texts are on the stack, and so have their order. Of numbers, elements
     * of arrays go first: in SWAP i, a(i) the i is still needed for that. */
    int first = !is_text && t[0].array < 0;
    for (int k = 0; k < 2; k++) {
        int i = k ^ first, from = at[1 - i];
        if (t[i].array >= 0)
            emit_index(c, is_text ? DO_STORE_TEXT : DO_STORE, t[i].array,
                       t[i].base, from);
        else if (is_text)
            emit(c, DO_SET, 0, t[i].at, 0, 0);
        else
            emit(c, DO_COPY, 0, from, 0, t[i].at);
    }
    c->text_need = max(c->text_need, 2);
}

static void dim(struct compiler *c)
{
    do {
        next_token(c);
        if (!is_name(c))
            return;
        const struct symbol *s = find_symbol(c, ARRAY, 0, &c->now);
        if (peek(c) != '(' || !s) {
            mistake(c, "DIM needs the largest index: DIM a(10)");
            return;
        }
        /* s is gone as soon as there are more names. */
        int array = s->index, base = c->value_count;
        indexes(c);
        if (!c->gave_up)
            finish_index(c, DO_DIM, array, base, 0);
    } while (c->now.kind == ',');
}

/* ---- loops -------------------------------------------------------------- */

/* The value as it is when the loop begins. */
static int kept_value(struct compiler *c, int changes)
{
    struct value v = take_value(c, NUMBERS);
    if (v.origin == A_CONSTANT && !changes)
        return v.at;
    int at = own_number(c);
    emit(c, DO_COPY, 0, v.at, 0, at);
    return at;
}

static void for_statement(struct compiler *c)
{
    next_token(c);
    struct target t = get_target(c);
    if (t.type == TEXTS || t.array >= 0)
        mistake(c, "FOR counts with a variable for a number.");
    if (!c->gave_up && !accept(c, '='))
        out_of_place(c);
    number_expression(c);
    if (!c->gave_up && !accept_word(c, TO))
        mistake(c, "there is no TO for this FOR.");
    number_expression(c);
    if (accept_word(c, STEP))
        number_expression(c);
    else
        push_constant(c, 1);
    if (c->gave_up)
        return;

    /* If the step isn't whole, DO_FOR changes the limit a little. */
    const struct value *by = &c->values[c->value_count - 1];
    int whole = by->origin == A_CONSTANT && is_whole(&c->b->numbers[by->at]);
    int step = kept_value(c, 0), limit = kept_value(c, !whole);
    store(c, &t);
    emit(c, DO_FOR, 0, t.at, limit, step);
    int leave = emit(c, DO_MORE, 0, 0, 0, 0);
    struct block *k = new_block(c, FOR);
    k->leave = leave;
    k->variable = (unsigned short)t.at;
    k->limit = (unsigned short)limit;
    k->step = (unsigned short)step;
    whole_block(c, k);
}

static void next_statement(struct compiler *c)
{
    char text[NAME_SIZE] = "";
    do {
        int with_name, at = 0, i;
        next_token(c);
        with_name = !at_end(c);
        if (with_name) {
            if (!is_name(c))
                return;
            name_text(c, c->now.start, c->now.length, text);
            at = variable(c, &c->now);
            next_token(c);
        }
        /* FOR i = 1 TO 9: IF a(i) THEN NEXT i: a loop can have several. */
        for (;;) {
            i = c->block_count - 1;
            while (i >= 0 && c->blocks[i].kind == THEN)
                i--;
            if (i < 0 || !with_name || c->blocks[i].kind != FOR ||
                c->blocks[i].variable == at || !c->blocks[i].after ||
                i != c->block_count - 1)
                break;
            end_block(c, c->blocks[i].after);
        }
        struct block *k = i < 0 ? 0 : &c->blocks[i];
        if (!k || k->kind != FOR) {
            ending(c, FOR, "NEXT");
            return;
        }
        if (with_name && k->variable != at) {
            while (i >= 0 && (c->blocks[i].kind != FOR ||
                              c->blocks[i].variable != at))
                i--;
            if (i < 0)
                mistake(c, "there is no FOR %s for this NEXT.", text);
            else
                mistake(c, "the FOR in line %d has no NEXT yet.", k->line);
            return;
        }
        emit(c, DO_NEXT, 0, k->variable, k->limit, k->step);
        emit(c, DO_MORE, 0, 0, 0, k->again);
        k->after = c->code_count;
        if (i == c->block_count - 1)
            end_block(c, c->code_count);
        new_statement(c);
    } while (c->now.kind == ',');
}

/* The condition of WHILE or UNTIL: jump if the loop goes on, or if not. */
static int loop_condition(struct compiler *c, int go_on, int others)
{
    int is_while = is_word(c, WHILE);
    next_token(c);
    number_expression(c);
    return jump_if(c, is_while == go_on, others);
}

static void loop_statement(struct compiler *c, int kind)
{
    struct block *k = kind == LOOP ? ending(c, DO, "LOOP") :
                      new_block(c, kind);
    int has_condition = 1;
    if (!k)
        return;
    if (kind != WHILE) {
        next_token(c);
        has_condition = is_word(c, WHILE) || is_word(c, UNTIL);
    }
    if (kind != LOOP) {
        if (has_condition) {
            k->leave = loop_condition(c, 0, 0);
            whole_block(c, k);
        }
        return;
    }
    if (has_condition)
        lead(c, loop_condition(c, 1, 0), k->again);
    else
        jump(c, DO_JUMP, 0, k->again);
    end_block(c, c->code_count);
}

static void wend(struct compiler *c)
{
    const struct block *k = ending(c, WHILE, "WEND");
    if (!k)
        return;
    next_token(c);
    jump(c, DO_JUMP, 0, k->again);
    end_block(c, c->code_count);
}

/* EXIT, or END, and the word behind it. */
static void exit_statement(struct compiler *c)
{
    next_token(c);
    int kind = c->now.kind == WORD ? (int)c->now.word->kind : 0;
    int i = c->block_count - 1;
    if (kind == SUB || kind == FUNCTION) {
        if (!c->scope ||
            !c->b->routines[c->scope - 1].gives != (kind == SUB)) {
            mistake(c, "this EXIT %s isn't in a %s.", c->now.word->name,
                    c->now.word->name);
            return;
        }
        emit(c, DO_LEAVE, 0, 0, 0, 0);
    } else if (kind == FOR || kind == WHILE || kind == DO) {
        while (i >= 0 && c->blocks[i].kind != kind)
            i--;
        if (i < 0) {
            mistake(c, "this EXIT %s isn't in a %s.", c->now.word->name,
                    c->now.word->name);
            return;
        }
        c->blocks[i].leave = jump(c, DO_JUMP, 0, c->blocks[i].leave);
    } else {
        out_of_place(c);
        return;
    }
    next_token(c);
}

/* ---- SUB and FUNCTION --------------------------------------------------- */

/* Is there a SUB or FUNCTION with this name? Then nothing else in a routine can
 * have it. */
static int is_taken(struct compiler *c)
{
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &c->now);
    if (!s)
        return 0;
    const struct routine *r = &c->b->routines[s->index];
    mistake(c, "there is a %s %s already, in line %d.",
            r->gives ? "FUNCTION" : "SUB", c->b->names + r->name, r->line);
    return 1;
}

static void begin_routine(struct compiler *c)
{
    if (c->scope) {
        const struct routine *in = &c->b->routines[c->scope - 1];
        c->line = in->line;
        mistake(c, "%s has no END %s.", c->b->names + in->name,
                in->gives ? "FUNCTION" : "SUB");
    }
    no_blocks(c);
    next_token(c);
    if (c->gave_up || !is_name(c))
        return;
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &c->now);
    if (!s) {
        out_of_place(c);
        return;
    }
    struct routine *r = &c->b->routines[s->index];

    c->around = jump(c, DO_JUMP, 0, 0);
    r->start = c->code_count;
    c->scope = s->index + 1;
    c->own_number_count = c->own_text_count = 0;
    memcpy(c->outside, c->between, sizeof(c->between));
    memset(c->between, 0, sizeof(c->between));
    c->text_need_outside = c->text_need;
    c->text_need = 0;

    next_token(c);
    if (accept(c, '(') && !accept(c, ')')) {
        for (;;) {
            if (!is_name(c) || is_taken(c))
                return;
            if (find_symbol(c, VARIABLE, c->scope, &c->now)) {
                mistake(c, "two parameters can't have the same name.");
                return;
            }
            own_variable(c, &c->now);
            next_token(c);
            if (!accept(c, ','))
                break;
        }
        if (!accept(c, ')'))
            out_of_place(c);
    }
}

static void end_routine(struct compiler *c, int kind)
{
    const char *word = c->now.word->name;
    if (!c->scope) {
        mistake(c, "there is no %s for this END %s.", word, word);
        return;
    }
    no_blocks(c);
    struct routine *r = &c->b->routines[c->scope - 1];
    if (!r->gives != (kind == SUB)) {
        mistake(c, "%s has to end with END %s.", c->b->names + r->name,
                r->gives ? "FUNCTION" : "SUB");
        return;
    }
    emit(c, DO_LEAVE, 0, 0, 0, 0);
    lead(c, c->around, c->code_count);

    r->numbers = c->slot_count;
    r->number_count = c->own_number_count;
    r->texts = c->slot_count + c->own_number_count;
    r->text_count = c->own_text_count;
    r->text_need = c->text_need;
    int count = r->number_count + r->text_count;
    for (int i = 0; i < count; i++) {
        if (!room_for(c, &c->b->slots, &c->slot_room, c->slot_count,
                      sizeof(*c->b->slots)))
            return;
        c->b->slots[c->slot_count++] = i < r->number_count ?
            c->own_numbers[i] : c->own_texts[i - r->number_count];
    }
    note_between(c, &r->between);
    memcpy(c->between, c->outside, sizeof(c->between));
    c->text_need = c->text_need_outside;
    c->scope = 0;
    next_token(c);
}

static void end_statement(struct compiler *c)
{
    next_token(c);
    int kind = c->now.kind == WORD ? (int)c->now.word->kind : 0;
    if (kind == IF) {
        if (ending(c, IF, "END IF")) {
            end_block(c, c->code_count);
            next_token(c);
        }
    } else if (kind == SUB || kind == FUNCTION) {
        end_routine(c, kind);
    } else if (kind == FOR || kind == WHILE || kind == DO) {
        mistake(c, "%s ends with %s.", c->now.word->name, end_of(kind));
    } else {
        last_statement(c);
    }
}

static void return_statement(struct compiler *c)
{
    int gives = c->scope ? c->b->routines[c->scope - 1].gives : 0;
    next_token(c);
    if (at_end(c)) {
        emit(c, DO_RETURN, 0, 0, 0, 0);
    } else if (!gives) {
        mistake(c, "only a FUNCTION can RETURN a value.");
    } else if (expression(c)) {
        struct value v = take_value(c, gives);
        emit(c, DO_LEAVE, gives, v.at, 0, 0);
    }
}

static void local(struct compiler *c)
{
    char text[NAME_SIZE];
    if (!c->scope) {
        mistake(c, "LOCAL can only be in a SUB or FUNCTION.");
        return;
    }
    do {
        next_token(c);
        if (!is_name(c) || is_taken(c))
            return;
        const struct symbol *s = find_symbol(c, VARIABLE, 0, &c->now);
        name_text(c, c->now.start, c->now.length, text);
        if (peek(c) == '(') {
            mistake(c, "an array can't be LOCAL.");
        } else if (find_symbol(c, VARIABLE, c->scope, &c->now)) {
            mistake(c, "%s belongs to this %s already.", text,
                    c->b->routines[c->scope - 1].gives ? "FUNCTION" : "SUB");
        } else if (s && s->used == c->scope) {
            mistake(c, "%s is used here before it is LOCAL.", text);
        } else {
            own_variable(c, &c->now);
            next_token(c);
        }
    } while (c->now.kind == ',');
}

/* What comes behind the bracket that follows this name? 0 if that is the end
 * of the statement. If not, the bracket belongs to the first value:
 * draw (a + b) / 2, c. */
static int behind_bracket(struct compiler *c)
{
    struct token now = c->now;
    int at = c->at, depth = 0;
    do {
        next_token(c);
        depth += (c->now.kind == '(') - (c->now.kind == ')');
    } while (depth > 0 && c->now.kind != LINE_END && c->now.kind != THE_END);
    if (!depth)
        next_token(c);
    int kind = !depth && at_end(c) ? 0 : c->now.kind;
    if (!c->gave_up) {          /* back to where it was */
        c->now = now;
        c->at = at;
    }
    return kind;
}

/* The name of a SUB, or of a FUNCTION whose value nobody wants. */
static void call_statement(struct compiler *c, int routine)
{
    const struct routine *r = &c->b->routines[routine];
    int behind = peek(c) == '(' ? behind_bracket(c) : -1;
    int bracket = behind == 0, base = c->value_count;
    if (behind == '=' && r->gives) {            /* f(x) = 2 * x */
        mistake(c, "%s is a FUNCTION: RETURN gives its value.",
                c->b->names + r->name);
        return;
    }
    next_token(c);
    if (bracket)
        next_token(c);
    if (bracket ? c->now.kind != ')' : !at_end(c)) {
        while (expression(c) && accept(c, ','))
            ;
    }
    if (bracket && !accept(c, ')'))
        out_of_place(c);
    if (c->gave_up)
        return;
    finish_call(c, routine, base);
    if (r->gives == TEXTS)
        emit(c, DO_DROP, 0, 0, 0, 0);
}

static void call_word(struct compiler *c)
{
    char text[NAME_SIZE];
    next_token(c);
    if (!is_name(c))
        return;
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &c->now);
    if (s)
        call_statement(c, s->index);
    else
        mistake(c, "there is no SUB %s.",
                name_text(c, c->now.start, c->now.length, text));
}

/* ---- PRINT, INPUT and DATA ---------------------------------------------- */

/* The number of a file, with or without its #. */
static void file_number(struct compiler *c, const char *name,
                        const char *form)
{
    accept(c, '#');
    if (at_end(c) || (expression(c) && c->values[0].type == TEXTS))
        show_use(c, name, form);
}

/* PRINT #1, and the like. The number is the first value of the statement, and
 * stays that until this is over. */
static void begin_file(struct compiler *c, const char *name, const char *form)
{
    c->part_count = c->written = 0;
    file_number(c, name, form);
    if (!accept(c, ',') && !at_end(c))
        show_use(c, name, form);
}

/* The steps for the parts of a PRINT or WRITE # that are there so far. The
 * texts of all of them are on the stack. */
static void write_parts(struct compiler *c, int to_file)
{
    const struct value *v = c->values + to_file;
    int file = to_file ? c->values[0].at : 0, all = c->text_values, left = all;
    for (int i = 0; i < c->part_count; i++) {
        int op = c->parts[i], from = 0, over = 0;
        if (op != DO_PRINT_COMMA && op != DO_PRINT_LINE) {
            from = v->type == TEXTS ? left-- : v->at;
            over = v->type == TEXTS && !left ? all : 0;
            v++;
        }
        emit(c, op, c->written++ > 0, from, file, over);
    }
    c->part_count = c->text_values = 0;
    c->value_count = to_file;
}

/*
 * One more part. If it has a value, that is the last one. The screen shows it
 * at once, but for a file all of the statement is worked out first, and then
 * comes there in one go. So no half of a line is there if a value is wrong, and
 * a FUNCTION in the statement can write lines of its own. Only with very many
 * parts it takes several goes.
 */
static void add_part(struct compiler *c, enum op op, int to_file)
{
    c->parts[c->part_count++] = (unsigned char)op;
    if (!to_file || c->part_count == MOST_PARTS)
        write_parts(c, to_file);
}

static void print(struct compiler *c)
{
    int new_line = 1, was_text = 0;     /* the last thing was "..." */
    int to_file;
    next_token(c);
    to_file = c->now.kind == '#';
    if (to_file)
        begin_file(c, "PRINT #", "PRINT #1, a; b$");
    while (!at_end(c)) {
        int is_text = c->now.kind == TEXT;
        if (accept(c, ';')) {
            new_line = was_text = 0;
        } else if (accept(c, ',')) {
            add_part(c, DO_PRINT_COMMA, to_file);
            new_line = was_text = 0;
        } else {
            /* Old programs leave out the ; beside a text in quotes. */
            if (new_line == 2 && !was_text && !is_text)
                break;
            int tab = accept_word(c, TAB);
            if (tab ? !number_expression(c) : !expression(c))
                return;
            add_part(c, tab ? DO_PRINT_TAB :
                     c->values[c->value_count - 1].type == TEXTS ?
                     DO_PRINT_TEXT : DO_PRINT_NUMBER, to_file);
            new_line = 2;
            was_text = is_text || tab;
        }
    }
    if (new_line)
        add_part(c, DO_PRINT_LINE, to_file);
    write_parts(c, to_file);
}

static void write_statement(struct compiler *c, const struct word *w)
{
    if (c->now.kind != '#') {
        show_form(c, w);
        return;
    }
    int comma = 0;
    begin_file(c, w->name, w->form);
    for (; !at_end(c); comma = 1) {
        if (comma && !accept(c, ',') && !accept(c, ';')) {
            out_of_place(c);
            return;
        }
        if (!expression(c))
            return;
        add_part(c, c->values[c->value_count - 1].type == TEXTS ?
                 DO_WRITE_TEXT : DO_WRITE, 1);
    }
    add_part(c, DO_PRINT_LINE, 1);
    write_parts(c, 1);
}

/* The place for what READ and INPUT # note at their beginning: how far all has
 * been read. RESUME needs that. */
static int mark(struct compiler *c)
{
    return c->catches ? between(c, MOST_VALUES) : 0;
}

/* INPUT #1, a, b$ and LINE INPUT #1, a$ */
static void input_from_file(struct compiler *c, int whole_line)
{
    const char *form = whole_line ? "LINE INPUT #1, a$" : "INPUT #1, a, b$";
    const char *name = whole_line ? "LINE INPUT" : "INPUT #";
    int has_sign = c->now.kind == '#', more = 0;
    begin_file(c, name, form);
    if (at_end(c) || !has_sign)
        show_use(c, name, form);
    keep_values(c, 1);                  /* INPUT #n, n, a */
    do {
        struct token wanted = c->now;
        struct target t = get_target(c);
        if (c->gave_up)
            return;
        if (t.type == TEXTS) {
            emit(c, whole_line ? DO_FILE_LINE : DO_FILE_TEXT, more,
                 c->values[0].at, mark(c), 0);
            push_text(c);
        } else if (whole_line) {
            no_dollar(c, &wanted);
        } else {
            push_number(c, DO_FILE_NUMBER, more, c->values[0].at, mark(c));
        }
        store(c, &t);
        more = 1;
    } while (!whole_line && accept(c, ','));
}

static void input(struct compiler *c, int whole_line)
{
    const char *form = whole_line ? "LINE INPUT \"Text? \"; a$" : INPUT_FORM;
    const char *name = whole_line ? "LINE INPUT" : "INPUT";
    int question = 0, mark = 1, count = 0, types = 0, last = 0;
    next_token(c);
    if (c->now.kind == '#' || c->now.kind == NUMBER) {
        input_from_file(c, whole_line);
        return;
    }
    if (c->now.kind == TEXT) {
        question = text_constant(c);
        next_token(c);
        mark = c->now.kind == ';';
        if (!accept(c, ';') && !accept(c, ',')) {
            show_use(c, name, form);
            return;
        }
    } else if (c->now.kind == '(') {
        show_use(c, name, form);
        return;
    }
    int step = emit(c, DO_INPUT, mark, question, 0, 0);
    do {
        struct token wanted = c->now;
        struct target t = get_target(c);
        if (whole_line && t.type == NUMBERS)
            no_dollar(c, &wanted);
        if (c->gave_up)
            return;
        if (count == MOST_ARGS) {
            mistake(c, "INPUT can't ask for more than %d values.", MOST_ARGS);
            return;
        }
        types |= (t.type == TEXTS) << count++;
        if (t.type == TEXTS) {
            last = emit(c, DO_INPUT_TEXT, 0, 0, 0, 0);
            push_text(c);
        } else {
            last = push_number(c, DO_INPUT_NUMBER, 0, 0, 0);
        }
        store(c, &t);
    } while (!whole_line && accept(c, ','));
    /* It gets all that is left, also spaces in front if it's a whole line. */
    c->b->code[last].x = (unsigned char)(whole_line ? WHOLE_LINE : THE_REST);
    c->b->code[step].b = (unsigned short)count;
    c->b->code[step].c = (unsigned short)types;
}

static void read_statement(struct compiler *c)
{
    int more = 0;
    do {
        next_token(c);
        if (c->now.kind == '#')
            mistake(c, "READ takes what is in DATA. This reads from a file: "
                       "INPUT #1, a, b$");
        struct target t = get_target(c);
        if (c->gave_up)
            return;
        if (t.type == TEXTS) {
            emit(c, DO_READ_TEXT, more, 0, mark(c), 0);
            push_text(c);
        } else {
            push_number(c, DO_READ_NUMBER, more, 0, mark(c));
        }
        store(c, &t);
        more = 1;
    } while (c->now.kind == ',');
}

static void data(struct compiler *c)
{
    struct basic *b = c->b;
    int start, length, more, as_name = peek(c) == '=';
    do {
        more = next_item(c, &start, &length);
        if (as_name && length > 1) {    /* data = 5, but not DATA =, <, > */
            mistake(c, "DATA is a word of BASIC and can't be a name.");
            return;
        }
        as_name = 0;
        if (!room_for(c, &b->items, &c->item_room, b->item_count,
                      sizeof(*b->items)))
            return;
        b->items[b->item_count++] = c->data_size;
        while (c->data_size + length >= c->data_room)
            if (!grow_list(b, &b->data, &c->data_room, c->data_room, 1)) {
                give_up(c);
                return;
            }
        if (c->text[start - 1] == '"')
            length = unquote(b->data + c->data_size, c->text + start, length);
        else
            memcpy(b->data + c->data_size, c->text + start, (size_t)length);
        c->data_size += length;
        b->data[c->data_size++] = '\0';
    } while (more);
}

/* ---- files -------------------------------------------------------------- */

/* PRINT # and the others that read and write are above. */

static void open_statement(struct compiler *c, const struct word *w)
{
    int way = 0;
    if (at_end(c) || c->now.kind == '#') {
        show_form(c, w);
        return;
    }
    if (expression(c) && c->now.kind == '.')
        out_of_place(c);        /* scores.txt without its quotes */
    take_value(c, TEXTS);
    if (accept_word(c, FOR))
        way = is_word(c, INPUT) ? FOR_INPUT :
              is_called(c, "OUTPUT") ? FOR_OUTPUT :
              is_called(c, "APPEND") ? FOR_APPEND : 0;
    if (!way) {
        mistake(c, "OPEN needs FOR INPUT, OUTPUT or APPEND: %s", w->form);
        return;
    }
    next_token(c);
    if (!is_called(c, "AS")) {
        show_form(c, w);
        return;
    }
    next_token(c);
    file_number(c, w->name, w->form);
    emit(c, DO_OPEN, way, take_value(c, NUMBERS).at, 0, 0);
}

static void close_statement(struct compiler *c, const struct word *w)
{
    if (at_end(c)) {
        emit(c, DO_CLOSE, 0, 0, 0, 0);
        return;
    }
    do {
        new_statement(c);       /* if one can't be saved, go on with others */
        file_number(c, w->name, w->form);
        emit(c, DO_CLOSE, 1, take_value(c, NUMBERS).at, 0, 0);
    } while (accept(c, ','));
}

/* ---- the others --------------------------------------------------------- */

static int is_action(const struct compiler *c, enum op op)
{
    return c->now.kind == WORD && c->now.word->kind == AN_ACTION &&
           c->now.word->op == op;
}

/* RESUME 0 and ON ERROR GOTO 0 mean no line. */
static int no_line(struct compiler *c)
{
    if (c->now.kind != NUMBER || c->now.number != 0)
        return 0;
    next_token(c);
    return 1;
}

static void on_error_statement(struct compiler *c)
{
    int resumes;
    next_token(c);
    resumes = is_action(c, DO_RESUME);
    if (!resumes && is_jump(c) != GOTO) {
        show_use(c, "ON ERROR",
                 "ON ERROR GOTO 100 or ON ERROR RESUME NEXT");
        return;
    }
    if (c->scope)
        c->b->routines[c->scope - 1].catches = 1;
    int step = emit(c, DO_CATCH, resumes ? THE_NEXT : ELSEWHERE, 0, 0, 0);
    next_token(c);
    if (resumes && !accept_word(c, NEXT))
        show_use(c, "ON ERROR", "ON ERROR RESUME NEXT");
    else if (!resumes && no_line(c))
        c->b->code[step].x = THE_SAME;
    else if (!resumes)
        refer(c, step);
}

static void resume_statement(struct compiler *c)
{
    int next = accept_word(c, NEXT), same = !next && (at_end(c) || no_line(c));
    int step = emit(c, DO_RESUME, next ? THE_NEXT : same ? THE_SAME :
                    ELSEWHERE, 0, 0, 0);
    if (!next && !same)
        refer(c, step);
}

static void on(struct compiler *c)
{
    next_token(c);
    if (is_action(c, DO_ERROR)) {
        on_error_statement(c);
        return;
    }
    number_expression(c);
    struct value v = take_value(c, NUMBERS);
    int kind = is_jump(c), count = 0;
    if (!kind && !c->gave_up) {
        mistake(c, "ON needs a GOTO or GOSUB: ON n GOTO 100, 200");
        return;
    }
    int step = emit(c, DO_ON, kind == GOSUB, v.at, 0, 0);
    do {
        next_token(c);
        refer(c, emit(c, DO_MORE, 0, 0, 0, 0));
        count++;
    } while (c->now.kind == ',');
    c->b->code[step].b = (unsigned short)count;
}

/* BOX 1, 2, 3, 4 and the like. */
static void usual_action(struct compiler *c, const struct word *w)
{
    int base = c->value_count;
    c->action = w;
    if (!at_end(c))
        while (expression(c) && accept(c, ','))
            ;
    c->action = 0;
    if (!c->gave_up)
        finish_word(c, w, base);
}

static void action(struct compiler *c)
{
    const struct word *w = c->now.word;
    next_token(c);
    if (w->op == DO_LINE && is_word(c, INPUT))
        input(c, 1);
    else if (w->op == DO_OPEN)
        open_statement(c, w);
    else if (w->op == DO_CLOSE)
        close_statement(c, w);
    else if (w->op == DO_WRITE)
        write_statement(c, w);
    else if (w->op == DO_RESUME)
        resume_statement(c);
    else
        usual_action(c, w);
}

/* These came later than all others, so OPEN = 1 can be from a program that is
 * older. */
static int came_later(const struct word *w)
{
    return (w->op >= DO_OPEN && w->op < DO_SOUND) || w->op == DO_ERROR ||
           w->op == DO_RESUME;
}

/* A statement that begins with a name, or with a word of BASIC that can be
 * one. */
static void named(struct compiler *c)
{
    char text[NAME_SIZE], behind = peek(c);
    const struct word *w = c->now.word;
    const struct symbol *s = find_symbol(c, ROUTINE, 0, &c->now);
    name_text(c, c->now.start, c->now.length, text);
    if (behind == '=' && w && w->kind == AN_ACTION && !s &&
        !c->is_name[w->op] && !came_later(w)) {
        show_form(c, w);        /* COLOR = 3 would do nothing at all */
    } else if (behind == '=' ||
               (behind == '(' && find_symbol(c, ARRAY, 0, &c->now))) {
        assign(c);
    } else if (s) {
        call_statement(c, s->index);
    } else if (w && w->kind == AN_ACTION) {
        action(c);
    } else if (w) {
        mistake(c, "%s gives a value: use it in PRINT or behind =.",
                w->name);
    } else if (!is_variable(c, &c->now) &&
               (absent(c, &c->now) ||
                (behind == '#' && is_called(c, "FIELD")) ||
                (behind == '"' && is_called(c, "NAME")))) {
        not_here(c, &c->now);
    } else if (behind == '(') {
        not_known(c, &c->now, "SUB");
    } else {
        /* A word that isn't known, or something from another language, such
         * as a[1] = 5 or x++? What has a value can begin with a sign, and the
         * number of a file with #. */
        int known = is_variable(c, &c->now);
        next_token(c);
        behind = peek(c);
        int sign = c->now.kind == '-' || c->now.kind == '+' ?
                   behind == '=' || behind == c->now.kind :
                   is_strange(c) && c->now.kind != '#';
        if (known || sign)
            out_of_place(c);
        else
            mistake(c, "%s isn't known.", text);
    }
}

static void statement(struct compiler *c)
{
    int kind = c->now.kind == WORD ? (int)c->now.word->kind : -1;
    c->value_count = c->text_values = 0;        /* also after a mistake */
    if (c->now.kind == '?')
        kind = PRINT;
    if (c->now.kind == NAME || kind == A_FUNCTION || kind == AN_ACTION) {
        named(c);
        return;
    }
    switch (kind) {
    case CALL:     call_word(c); break;
    case DATA:     data(c); break;
    case DIM:      dim(c); break;
    case ELSE:     else_statement(c); break;
    case ELSEIF:   elseif_statement(c); break;
    case END:      end_statement(c); break;
    case EXIT:     exit_statement(c); break;
    case FOR:      for_statement(c); break;
    case FUNCTION:
    case SUB:      begin_routine(c); break;
    case GO:
    case GOSUB:
    case GOTO:
        kind = is_jump(c);
        next_token(c);
        refer(c, emit(c, kind == GOSUB ? DO_GOSUB : DO_JUMP, 0, 0, 0, 0));
        break;
    case IF:       if_statement(c); break;
    case INPUT:    input(c, 0); break;
    case LET:
        next_token(c);
        assign(c);
        break;
    case LOCAL:    local(c); break;
    case NEXT:     next_statement(c); break;
    case ON:       on(c); break;
    case PRINT:    print(c); break;
    case READ:     read_statement(c); break;
    case REM:      skip_line(c); break;
    case RETURN:   return_statement(c); break;
    case SWAP:     swap(c); break;
    case WEND:     wend(c); break;
    case WHILE:
    case DO:
    case LOOP:     loop_statement(c, kind); break;
    case UNTIL:
        mistake(c, "UNTIL belongs behind DO or LOOP: LOOP UNTIL a > 5");
        break;
    case STOP:
        next_token(c);
        last_statement(c);
        break;
    case ENDIF:
        if (ending(c, IF, "ENDIF")) {
            end_block(c, c->code_count);
            next_token(c);
        }
        break;
    case RESTORE:
        next_token(c);
        kind = emit(c, DO_RESTORE, 0, 0, 0, 0);
        if (!at_end(c))
            refer(c, kind);
        break;
    default:
        out_of_place(c);
    }
}

/* ---- the text ----------------------------------------------------------- */

/* Is this word a label? DATA: is one, but CLS: is not, as something can come
 * behind it, nor is LOOP: unless it is all there is in the line. CLOSE: and
 * RESUME: are if there is a GOTO or GOSUB for them: see came_later. */
static int is_label(struct compiler *c)
{
    static const unsigned char alone[] = {
        DO, ELSE, END, ENDIF, NEXT, PRINT, REM, RESTORE, RETURN, STOP, WEND
    };
    if (peek(c) != ':' || (c->now.kind != NAME && c->now.kind != WORD) ||
        find_symbol(c, ROUTINE, 0, &c->now))
        return 0;               /* a SUB with this name is called */
    if (c->now.kind == NAME)
        return 1;
    const struct word *w = c->now.word;
    if (w->kind == LOOP) {
        struct token now = c->now;
        int at = c->at;
        next_token(c);
        char behind = peek(c);
        c->now = now;
        c->at = at;
        return behind == '\n';
    }
    for (unsigned i = 0; i < sizeof(alone); i++)
        if (w->kind == alone[i])
            return 0;
    if (w->op == DO_CLOSE || w->op == DO_RESUME)
        return c->is_goal[w->op];
    return w->kind != AN_ACTION || (*w->args && *w->args != '|');
}

static void begin_line(struct compiler *c)
{
    struct basic *b = c->b;
    int number = -1;
    if (c->now.kind == NUMBER) {
        number = c->now.number < 1e9 ? (int)c->now.number : -1;
        new_label(c);
        next_token(c);
    } else if (is_label(c)) {
        new_label(c);
        next_token(c);
    }
    /* Lines without a step of their own needn't be found again. */
    if (b->line_count && b->lines[b->line_count - 1].start == c->code_count)
        b->line_count--;
    if (room_for(c, &b->lines, &c->line_room, b->line_count,
                 sizeof(*b->lines)))
        b->lines[b->line_count++] = (struct line){
            c->code_count, c->line, number
        };
}

static void whole_text(struct compiler *c)
{
    int fresh = 1;
    next_token(c);
    while (c->now.kind != THE_END) {
        if (fresh)
            begin_line(c);
        fresh = c->now.kind == LINE_END;
        if (fresh) {
            end_line(c);
            next_token(c);
        } else if (!accept(c, ':') && c->now.kind != THE_END) {
            new_statement(c);
            statement(c);
            if (!c->goes_on && !at_end(c))
                out_of_place(c);
            c->goes_on = 0;
        }
    }
    end_line(c);
    if (c->scope && !c->gave_up) {
        const struct routine *r = &c->b->routines[c->scope - 1];
        no_blocks(c);
        c->line = r->line;
        mistake(c, "%s has no END %s.", c->b->names + r->name,
                r->gives ? "FUNCTION" : "SUB");
    }
    no_blocks(c);
    new_statement(c);
    last_statement(c);
    note_between(c, &c->b->between);
}

/* ---- the first look ----------------------------------------------------- */

/* Which names are arrays, SUBs and FUNCTIONs? They can be used before the text
 * comes to them. And which words of BASIC are variables here? */

static int add_name(struct compiler *c)
{
    int at = c->name_size, n = c->now.length;
    while (c->name_size + n >= c->name_room)
        if (!grow_list(c->b, &c->b->names, &c->name_room, c->name_room, 1))
            return give_up(c);
    memcpy(c->b->names + at, c->text + c->now.start, (size_t)n);
    c->b->names[at + n] = '\0';
    c->name_size += n + 1;
    return at;
}

/* A word such as PEN that isn't at the beginning of a statement: the program
 * has it as a name. */
static void note_name(struct compiler *c)
{
    if (c->now.kind == WORD && c->now.word->kind == AN_ACTION)
        c->is_name[c->now.word->op] = 1;
}

static void find_arrays(struct compiler *c)
{
    char text[NAME_SIZE];
    do {
        next_token(c);
        if ((c->now.kind != NAME && (c->now.kind != WORD ||
                                     c->now.word->kind > AN_ACTION)) ||
            peek(c) != '(')
            return;             /* the second look says what is wrong */
        const struct symbol *old = find_symbol(c, ARRAY, 0, &c->now);
        struct token name = c->now;
        int count = 1, depth = 0;
        name_text(c, name.start, name.length, text);
        if (find_symbol(c, ROUTINE, 0, &name)) {
            mistake(c, "%s can't be an array and a SUB or FUNCTION.", text);
            return;
        }
        do {
            next_token(c);
            note_name(c);
            depth += (c->now.kind == '(') - (c->now.kind == ')');
            count += depth == 1 && c->now.kind == ',';
        } while (depth && c->now.kind != LINE_END && c->now.kind != THE_END);
        if (count > 3) {
            mistake(c, "an array can't have more than 3 indexes.");
            return;
        }
        if (old && c->b->arrays[old->index].dimensions != count) {
            mistake(c, "%s has another number of indexes in another DIM.",
                    text);
            return;
        }
        if (!old && !c->gave_up) {
            if (!room_for(c, &c->b->arrays, &c->array_room, c->array_count,
                          sizeof(*c->b->arrays)))
                return;
            struct array *a = &c->b->arrays[c->array_count];
            struct token here = c->now;
            memset(a, 0, sizeof(*a));
            a->dimensions = (unsigned char)count;
            a->is_text = type_of(c, &name) == TEXTS;
            c->now = name;
            a->name = add_name(c);
            c->now = here;
            add_symbol(c, ARRAY, 0, c->array_count++, &name);
        }
        next_token(c);
    } while (c->now.kind == ',');
}

static void find_routine(struct compiler *c, int gives)
{
    next_token(c);
    if (!is_name(c))
        return;
    if (is_taken(c))
        return;
    if (find_symbol(c, ARRAY, 0, &c->now)) {
        mistake(c, "an array has this name already.");
        return;
    }
    if (c->routine_count == MOST_ROUTINES) {
        mistake(c, "this program is too long.");
        return;
    }
    if (!room_for(c, &c->b->routines, &c->routine_room, c->routine_count,
                  sizeof(*c->b->routines)))
        return;
    struct routine *r = &c->b->routines[c->routine_count];
    memset(r, 0, sizeof(*r));
    r->line = c->line;
    r->gives = (unsigned char)(gives ? type_of(c, &c->now) : 0);
    if (!gives && type_of(c, &c->now) == TEXTS) {
        mistake(c, "a SUB gives no value, so its name can't end with $.");
        return;
    }
    r->name = add_name(c);
    add_symbol(c, ROUTINE, 0, c->routine_count++, &c->now);

    int count = 0;
    next_token(c);
    if (!accept(c, '('))
        return;
    while (c->now.kind == NAME || c->now.kind == WORD) {
        if (count == MOST_ARGS) {
            mistake(c, "a SUB or FUNCTION can't take more than %d values.",
                    MOST_ARGS);
            return;
        }
        if (peek(c) == '(') {
            mistake(c, "a SUB or FUNCTION can't take a whole array.");
            return;
        }
        note_name(c);
        r->types |= (unsigned)(type_of(c, &c->now) == TEXTS) << count++;
        next_token(c);
        if (!accept(c, ','))
            break;
    }
    /* Whoever calls it has to know this before the text is there. */
    for (int i = 0; i < count; i++)
        r->text_args += r->types >> i & 1;
    r->number_args = count - r->text_args;
}

static void first_look(struct compiler *c)
{
    int fresh = 1;              /* a statement can begin here, */
    int list = 0, name = 0;     /* or the name of a variable: READ a, b */
    int label = 0;              /* or a label: ON n GOTO a, b */
    int depth = 0;              /* but not in brackets */
    int start, length;
    next_token(c);
    while (c->now.kind != THE_END) {
        const struct token t = c->now;
        int kind = t.kind == WORD ? (int)t.word->kind : -1;
        char behind = peek(c);
        if (kind == REM) {
            skip_line(c);
        } else if (kind == DATA && behind != ':') {
            while (next_item(c, &start, &length))
                ;
        } else if (kind == DIM) {
            find_arrays(c);
        } else if (fresh && (kind == SUB || kind == FUNCTION)) {
            find_routine(c, kind == FUNCTION);
        } else {
            if (!fresh)
                note_name(c);
            if (label && t.word)
                c->is_goal[t.word->op] = 1;
            c->catches |= !fresh && is_action(c, DO_ERROR);
            if (((fresh && behind == '=') || (name && behind != '(')) &&
                (kind == A_FUNCTION || kind == AN_ACTION || absent(c, &t)))
                variable(c, &t);
            next_token(c);
        }
        if (t.kind == LINE_END || t.kind == ':' || kind == THEN ||
            kind == ELSE || kind == LET || (fresh && t.kind == NUMBER)) {
            fresh = 1;
            list = name = label = depth = 0;
        } else {
            fresh = 0;
            label |= kind == GOTO || kind == GOSUB || kind == GO ||
                     kind == RESTORE || (t.word && t.word->op == DO_RESUME);
            depth += (t.kind == '(') - (t.kind == ')');
            if (kind == READ || kind == INPUT || kind == SWAP)
                list = name = 1;
            else
                name = kind == FOR || (list && !depth &&
                                       (t.kind == ',' || t.kind == ';'));
        }
    }
}

/* ERR and ERL are variables as all others, but a mistake changes them. */
static void find_variables(struct compiler *c)
{
    for (int i = 0; i < c->symbol_count && !c->gave_up; i++) {
        const struct symbol *s = &c->symbols[i];
        if (s->kind != VARIABLE || s->scope)
            continue;
        c->now = (struct token){ NAME, s->start, s->length, 0, 0 };
        if (is_called(c, "ERR"))
            c->b->err = s->index;
        else if (is_called(c, "ERL"))
            c->b->erl = s->index;
    }
}

/* From the beginning of the text. */
static void begin(struct compiler *c)
{
    c->at = utf8_mark(c->text, (uint32_t)c->size);
    c->line = 1;
    c->now.kind = THE_END;
}

void compile(struct basic *b, const char *text, int size)
{
    struct compiler *c = take_memory(b, sizeof(*c));
    if (!c) {
        memory_is_full(b);
        return;
    }
    memset(c, 0, sizeof(*c));
    c->b = b;
    c->text = text;
    c->size = size;
    c->line = 1;
    for (unsigned i = 0; i < sizeof(c->hash) / sizeof(c->hash[0]); i++)
        c->hash[i] = -1;
    /* Nothing uses the first place of these lists: 0 means that there is
     * none. */
    emit(c, DO_END, 0, 0, 0, 0);
    new_number(c);
    new_text_place(c);

    if (!c->gave_up) {
        begin(c);
        c->only_names = 1;
        first_look(c);
        c->only_names = 0;
    }
    if (!c->gave_up) {
        begin(c);
        whole_text(c);
        find_labels(c);
        find_variables(c);
    }
    b->text_need = c->text_need;
    give_memory(b, c->symbols);
    give_memory(b, c->labels);
    give_memory(b, c->references);
    give_memory(b, c->own_numbers);
    give_memory(b, c->own_texts);
    give_memory(b, c);
}
