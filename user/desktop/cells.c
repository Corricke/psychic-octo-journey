#include "draw.h"
#include "sheet.h"

/* The cells of a sheet, and everything that changes them. */

/* The most that all steps of a sheet take together, in bytes. There is always
 * the last one. */
#define KEPT_MOST (256 * 1024)
#define SLAB      4080

/* ---- memory ------------------------------------------------------------- */

/*
 * A sheet can have thousands of short texts. malloc would look through all of
 * them for each new one, and take 8 bytes more for each.
 */
struct slab {
    struct slab *next;
    char bytes[];
};
struct large {
    struct large *next, **place;
};

static void give(struct pool *p, void *block, int size)
{
    int n = (size + 7) / 8;
    struct large *l = (struct large *)block - 1;
    if (n < SIZES) {
        *(void **)block = p->spare[n];
        p->spare[n] = block;
        return;
    }
    *l->place = l->next;
    if (l->next)
        l->next->place = l->place;
    free(l);
}

static void *take(struct pool *p, int size)
{
    int n = (size + 7) / 8, i = n;
    if (n >= SIZES) {
        struct large *l = malloc(sizeof(*l) + (size_t)size);
        if (!l)
            return 0;
        l->place = &p->large;
        l->next = p->large;
        if (l->next)
            l->next->place = &l->next;
        p->large = l;
        return l + 1;
    }
    if (!p->spare[n] && p->left < n) {
        struct slab *new = malloc(SLAB);
        if (new) {
            if (p->left)
                give(p, p->rest, p->left * 8);
            new->next = p->slabs;
            p->slabs = new;
            p->rest = new->bytes;
            p->left = (int)(SLAB - sizeof(*new)) / 8;
        } else {                /* a part of a larger one that is free */
            while (i < SIZES && !p->spare[i])
                i++;
            if (i == SIZES)
                return 0;
        }
    }
    char *block = p->spare[i];
    if (!block) {
        block = p->rest;
        p->rest += n * 8;
        p->left -= n;
        return block;
    }
    p->spare[i] = *(void **)(void *)block;
    if (i > n)
        give(p, block + n * 8, (i - n) * 8);
    return block;
}

void sheet_give(struct sheet *s, void *block, int size)
{
    if (block)
        give(&s->pool, block, size);
}

static int forget_oldest(struct sheet *s);

void *sheet_take(struct sheet *s, int size)
{
    void *block;
    while (!(block = take(&s->pool, size)))
        if (!forget_oldest(s))
            return 0;
    return block;
}

char *sheet_text(struct sheet *s, const char *text)
{
    int size = (int)strlen(text) + 1;
    char *copy = sheet_take(s, size);
    if (copy)
        memcpy(copy, text, (size_t)size);
    return copy;
}

/* ---- what is there ------------------------------------------------------ */

/* The first place in a row that isn't left of this column. Mostly there are no
 * gaps. */
static int place_in(const struct row *r, int column)
{
    int low = 0, high = r->count;
    if (column < high && r->cells[column].column == column)
        return column;
    while (low < high) {
        int middle = (low + high) / 2;
        if (r->cells[middle].column < column)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

struct cell *sheet_next(const struct sheet *s, const struct area *a, int *row,
                        int *column)
{
    int last = min(a->bottom, s->count - 1);
    for (; *row <= last; ++*row, *column = a->left) {
        const struct row *r = &s->rows[*row];
        int i = place_in(r, *column);
        if (i < r->count && r->cells[i].column <= a->right) {
            *column = r->cells[i].column;
            return &r->cells[i];
        }
    }
    return 0;
}

const struct cell *sheet_cell(const struct sheet *s, int row, int column)
{
    struct area a = { row, column, row, column };
    return sheet_next(s, &a, &row, &column);
}

/* Of a cell that isn't there. */
static int usual_look(const struct sheet *s, int row, int column)
{
    int look = s->looks[column], other = row < s->count ? s->rows[row].look : 0;
    if (other & NUMBER_LOOK)
        look &= ~NUMBER_LOOK;
    return look | other;
}

int sheet_look(const struct sheet *s, int row, int column)
{
    const struct cell *c = sheet_cell(s, row, column);
    return c ? c->look : usual_look(s, row, column);
}

struct area sheet_used(const struct sheet *s)
{
    struct area a = { 0, 0, -1, -1 };
    for (int i = s->count - 1; i >= 0; i--) {
        const struct row *r = &s->rows[i];
        int n = r->count;
        while (n > 0 && r->cells[n - 1].kind == EMPTY)
            n--;
        if (n > 0) {
            a.bottom = max(a.bottom, i);
            a.right = max(a.right, r->cells[n - 1].column);
        }
    }
    return a;
}

/* ---- single cells ------------------------------------------------------- */

void sheet_lose(struct sheet *s, struct cell *c)
{
    if (c->kind == TEXT)
        sheet_give(s, c->text, (int)strlen(c->text) + 1);
    if (c->kind == FORMULA)
        formula_lose(s, c->formula);
    c->kind = NOTHING;
}

static int copy_cell(struct sheet *s, const struct cell *from, struct cell *to)
{
    *to = *from;
    if (from->kind == TEXT)
        return (to->text = sheet_text(s, from->text)) != 0;
    return from->kind != FORMULA || formula_copy(s, from, to);
}

/* Exchange a cell with another one. Either of them may be NOTHING. There is
 * room for it. */
static void swap_cell(struct sheet *s, int row, int column, struct cell *c)
{
    struct row *r = &s->rows[row];
    int i = place_in(r, column), after = r->count - i;
    struct cell *at = &r->cells[i], old = { .kind = NOTHING };
    int there = after > 0 && at->column == column;
    if (there)
        old = *at;
    if (!there && c->kind != NOTHING) {
        memmove(at + 1, at, (size_t)after * sizeof(*at));
        r->count++;
    } else if (there && c->kind == NOTHING) {
        memmove(at, at + 1, (size_t)(after - 1) * sizeof(*at));
        r->count--;
    }
    if (c->kind != NOTHING) {
        *at = *c;
        at->column = (unsigned char)column;
    }
    *c = old;
}

/* There are so many rows at least. */
static int reserve_rows(struct sheet *s, int count)
{
    struct row *rows;
    int more = min(count + count / 4 + 32, ROWS);
    if (count <= s->count)
        return 1;
    while (!(rows = realloc(s->rows, (size_t)more * sizeof(*rows)))) {
        if (more == count && !forget_oldest(s))
            return 0;
        more = count;
    }
    memset(rows + s->count, 0, (size_t)(more - s->count) * sizeof(*rows));
    s->rows = rows;
    s->count = more;
    return 1;
}

/* Make room for so many cells in a row. */
static int reserve(struct sheet *s, int row, int count)
{
    if (!reserve_rows(s, row + 1))
        return 0;
    struct row *r = &s->rows[row];
    int had = r->room * 4, room = (count + 3) & ~3;
    if (count <= had)
        return 1;
    struct cell *cells = sheet_take(s, room * (int)sizeof(*cells));
    if (!cells)
        return 0;
    if (had) {
        memcpy(cells, r->cells, r->count * sizeof(*cells));
        sheet_give(s, r->cells, had * (int)sizeof(*cells));
    }
    r->cells = cells;
    r->room = (unsigned char)(room / 4);
    return 1;
}

static int reserve_one(struct sheet *s, int row)
{
    return reserve(s, row, row < s->count ? s->rows[row].count + 1 : 1);
}

int sheet_add(struct sheet *s, int row, int column, struct cell *new)
{
    int ok = reserve_one(s, row);
    if (ok)
        swap_cell(s, row, column, new);
    sheet_lose(s, new);
    return ok;
}

int sheet_add_line(struct sheet *s, int row, int column, int width, int look)
{
    if (column >= 0) {
        s->widths[column] = (unsigned short)(!width ? 0 :
                                limit(width, WIDTH_LEAST, WIDTH_MOST));
        s->looks[column] = (unsigned char)look;
        return 1;
    }
    if (!reserve(s, row, 0))
        return 0;
    s->rows[row].look = (unsigned char)look;
    return 1;
}

/* ---- changes ------------------------------------------------------------ */

/* What has been done: doing it again takes it back. */
struct change {
    struct change *next;
    /* What comes next if it is done. Lines are rows or columns. */
    enum { SET, LOOK, LINES_IN, LINES_OUT, ORDER, WIDTH, COLUMN_LOOK,
           ROW_LOOK } what;
    short row, column;          /* one of them is -1 if this is about a whole
                                 * line, or several */
    union {
        struct cell cell;
        struct {
            int n, size;
            void *data;
        };
    };
};

struct step {
    struct step *older;
    struct change *changes;     /* the last one first */
    struct area where;
    int id, size;
};

/* The data for columns that come or go: how it is then for all of them. For
 * rows it is these rows themselves. */
struct columns {
    unsigned short widths[COLUMNS];
    unsigned char looks[COLUMNS];
};

/* The data for rows in another order: which one comes to the place of the
 * first one, and so on, each counted from the first. */
struct order {
    struct area a;
    unsigned short *from;
    struct cell spare[];        /* for one of them */
};
#define DONE 0x8000

static void shift_all(struct sheet *s, const struct shift *how)
{
    for (int i = 0; i < s->count; i++)
        for (int k = 0; k < s->rows[i].count; k++)
            if (s->rows[i].cells[k].kind == FORMULA)
                formula_shift(s->rows[i].cells[k].formula, how);
}

static void reverse(struct row *rows, int n)
{
    for (int i = 0; i < n / 2; i++) {
        struct row r = rows[i];
        rows[i] = rows[n - 1 - i];
        rows[n - 1 - i] = r;
    }
}

/* The rows in `data` come to this place, and as many at the end, where nothing
 * is, go there; or the other way round. So there are always equally many, and
 * nobody needs memory on the way back. */
static void move_rows(struct sheet *s, int at, int n, int come,
                      struct row *data)
{
    struct row *rows = s->rows + at;
    int all = s->count - at, first;
    if (all <= 0)
        return;
    n = min(n, all);
    first = come ? n : all - n;
    for (int i = 0; i < n; i++) {
        struct row *r = &rows[come ? all - n + i : i], old = *r;
        *r = data[i];
        data[i] = old;
    }
    reverse(rows, all);
    reverse(rows, first);
    reverse(rows + first, all - first);
}

/* There is nothing in columns that go. */
static void move_columns(struct sheet *s, int at, int n, struct columns *data)
{
    struct columns now;
    memcpy(now.widths, s->widths, sizeof(now.widths));
    memcpy(now.looks, s->looks, sizeof(now.looks));
    memcpy(s->widths, data->widths, sizeof(now.widths));
    memcpy(s->looks, data->looks, sizeof(now.looks));
    *data = now;
    for (int i = 0; i < s->count; i++) {
        struct row *r = &s->rows[i];
        for (int k = place_in(r, at); k < r->count; k++)
            r->cells[k].column = (unsigned char)(r->cells[k].column + n);
    }
}

/* The cells in some columns leave a row for one that has none there. */
static void move_cells(struct row *from, struct row *to, const struct area *a)
{
    int i = place_in(from, a->left), n = place_in(from, a->right + 1) - i;
    int k = place_in(to, a->left);
    struct cell *source = from->cells + i, *place = to->cells + k;
    if (n == 0)
        return;
    memmove(place + n, place, (size_t)(to->count - k) * sizeof(*place));
    memcpy(place, source, (size_t)n * sizeof(*place));
    memmove(source, source + n,
            (size_t)(from->count - i - n) * sizeof(*place));
    to->count = (unsigned short)(to->count + n);
    from->count = (unsigned short)(from->count - n);
}

/* Their formulas have come from a row that was so much further up. */
static void come_down(struct sheet *s, const struct area *a, int row, int by)
{
    struct area line = { row, a->left, row, a->right };
    struct shift how = { .how = COPIED, .rows = by };
    struct cell *c;
    for (int at = a->left; (c = sheet_next(s, &line, &row, &at)); at++)
        if (c->kind == FORMULA)
            formula_shift(c->formula, &how);
}

/* Each row makes room for the one that comes, and that one for the next, until
 * it is the turn of the first again. Then the order is the one that takes all
 * this back. */
static void reorder(struct sheet *s, struct order *o)
{
    struct row *rows = s->rows + o->a.top, spare = { o->spare, 0, 0, 0 };
    int n = o->a.bottom - o->a.top + 1;
    for (int i = 0; i < n; i++) {
        int to = i, from = o->from[i], next;
        if (from & DONE || from == i)
            continue;
        move_cells(&rows[i], &spare, &o->a);
        for (; from != i; to = from, from = next) {
            next = o->from[from];
            move_cells(&rows[from], &rows[to], &o->a);
            come_down(s, &o->a, o->a.top + to, to - from);
            o->from[from] = (unsigned short)(to | DONE);
        }
        move_cells(&spare, &rows[to], &o->a);
        come_down(s, &o->a, o->a.top + to, to - i);
        o->from[i] = (unsigned short)(to | DONE);
    }
    for (int i = 0; i < n; i++)
        o->from[i] &= (unsigned short)~DONE;
}

static void do_change(struct sheet *s, struct change *c)
{
    int old = 0, in_rows = c->column < 0, at = in_rows ? c->row : c->column;
    int row = c->row, column = c->column;
    struct area one = { row, column, row, column };
    struct cell *cell;
    struct shift how = { .how = in_rows ? MOVED_ROWS : MOVED_COLUMNS,
                         .at = at, .by = c->n };
    switch (c->what) {
    case SET:
        swap_cell(s, row, column, &c->cell);
        return;
    case LOOK:
        cell = sheet_next(s, &one, &row, &column);
        old = cell->look;
        cell->look = (unsigned char)c->n;
        break;
    case LINES_IN:              /* their own formulas are right */
        shift_all(s, &how);
        if (in_rows)
            move_rows(s, at, c->n, 1, c->data);
        else
            move_columns(s, at, c->n, c->data);
        c->what = LINES_OUT;
        return;
    case LINES_OUT:
        how.by = -c->n;
        if (in_rows)
            move_rows(s, at, c->n, 0, c->data);
        else
            move_columns(s, at, -c->n, c->data);
        shift_all(s, &how);
        c->what = LINES_IN;
        return;
    case ORDER:
        reorder(s, c->data);
        return;
    case WIDTH:
        old = s->widths[at];
        s->widths[at] = (unsigned short)c->n;
        break;
    case COLUMN_LOOK:
        old = s->looks[at];
        s->looks[at] = (unsigned char)c->n;
        break;
    case ROW_LOOK:
        old = s->rows[at].look;
        s->rows[at].look = (unsigned char)c->n;
        break;
    }
    c->n = old;
}

/* ---- steps -------------------------------------------------------------- */

static void lose_rows(struct sheet *s, struct row *rows, int n)
{
    for (; n > 0; n--, rows++) {
        while (rows->count > 0)
            sheet_lose(s, &rows->cells[--rows->count]);
        sheet_give(s, rows->cells, rows->room * 4 * (int)sizeof(struct cell));
    }
}

/* Has it got rows that aren't in the sheet? */
static int is_rows(const struct change *c)
{
    return (c->what == LINES_IN || c->what == LINES_OUT) && c->column < 0;
}

static void lose_change(struct sheet *s, struct change *c)
{
    if (c->what == SET) {
        sheet_lose(s, &c->cell);
    } else {
        if (is_rows(c))
            lose_rows(s, c->data, c->n);
        sheet_give(s, c->data, c->size);
    }
    sheet_give(s, c, sizeof(*c));
}

static void lose_step(struct sheet *s, struct step *step)
{
    while (step->changes) {
        struct change *c = step->changes;
        step->changes = c->next;
        lose_change(s, c);
    }
    s->steps -= step->size;
    sheet_give(s, step, sizeof(*step));
}

/* What there is now has a number: that of the step that led to it. */
static int state(const struct sheet *s)
{
    return s->undo ? s->undo->id : s->bottom;
}

int sheet_changed(const struct sheet *s)
{
    return state(s) != s->saved;
}

void sheet_saved(struct sheet *s)
{
    s->saved = state(s);
}

/* But not the one that is still being done. What could be done again goes
 * first. */
static int forget_oldest(struct sheet *s)
{
    struct step **place = s->redo ? &s->redo : &s->undo;
    if (!*place || (s->is_open && !s->redo && !s->undo->older))
        return 0;
    while ((*place)->older)
        place = &(*place)->older;
    if (!s->redo)
        s->bottom = (*place)->id;
    lose_step(s, *place);
    *place = 0;
    return 1;
}

static int begin(struct sheet *s)
{
    sheet_restart(s);
    struct step *new = sheet_take(s, sizeof(*new));
    if (!new)
        return 0;
    *new = (struct step){ .older = s->undo };
    s->undo = new;
    s->is_open = 1;
    return 1;
}

/* Do all changes of a step once more, the last one first: then it is the other
 * way round. */
static void turn(struct sheet *s, struct step *step)
{
    struct change *c = step->changes, *next;
    step->changes = 0;
    for (; c; c = next) {
        next = c->next;
        do_change(s, c);
        c->next = step->changes;
        step->changes = c;
    }
    sheet_restart(s);
}

/* So much memory belongs to something in a step. */
static int size_of(const struct cell *c)
{
    return c->kind == TEXT ? (int)strlen(c->text) + 1 :
           c->kind == FORMULA ? formula_size(c->formula) : 0;
}

/* The step is ready, or if it isn't ok, all of it is taken back. */
static int finish(struct sheet *s, int ok, const struct area *where)
{
    struct step *step = s->undo;
    if (!ok)
        turn(s, step);
    if (!ok || !step->changes) {
        s->is_open = 0;
        s->undo = step->older;
        lose_step(s, step);
        return ok;
    }
    while (s->redo)
        forget_oldest(s);
    step->where = *where;
    step->id = ++s->last_id;
    for (const struct change *c = step->changes; c; c = c->next) {
        step->size += (int)sizeof(*c);
        if (c->what == SET) {
            step->size += size_of(&c->cell);
            continue;
        }
        step->size += c->size;
        const struct row *r = c->data;
        for (int i = 0; is_rows(c) && i < c->n; i++)
            for (int k = 0; k < r[i].count; k++)
                step->size += (int)sizeof(struct cell) +
                              size_of(&r[i].cells[k]);
    }
    s->steps += step->size;
    while (s->steps > KEPT_MOST && forget_oldest(s))
        ;
    s->is_open = 0;
    sheet_restart(s);
    return 1;
}

/* A new change in the step, with so many bytes of data, which are 0. Or null:
 * there isn't enough memory. */
static struct change *add(struct sheet *s, int what, int row, int column,
                          int size)
{
    struct change *c = sheet_take(s, sizeof(*c));
    if (!c)
        return 0;
    *c = (struct change){ .next = s->undo->changes, .what = what,
                          .row = (short)row, .column = (short)column };
    if (size) {
        c->size = size;
        c->data = sheet_take(s, size);
        if (!c->data) {
            sheet_give(s, c, sizeof(*c));
            return 0;
        }
        memset(c->data, 0, (size_t)size);
    }
    s->undo->changes = c;
    return c;
}

/* Takes over what belongs to the new cell. */
static int set(struct sheet *s, int row, int column, struct cell *new)
{
    const struct cell *old = sheet_cell(s, row, column);
    if (new->kind == EMPTY && new->look == usual_look(s, row, column))
        new->kind = NOTHING;
    if (new->kind == NOTHING && !old)
        return 1;
    struct change *c = add(s, SET, row, column, 0);
    if (!c) {
        sheet_lose(s, new);
        return 0;
    }
    c->cell = *new;
    if (!reserve_one(s, row)) {
        s->undo->changes = c->next;
        lose_change(s, c);
        return 0;
    }
    do_change(s, c);
    return 1;
}

/* One of the things that are only a number. */
static int set_value(struct sheet *s, int what, int row, int column, int value)
{
    struct change *c = add(s, what, row, column, 0);
    if (!c)
        return 0;
    c->n = value;
    do_change(s, c);
    return 1;
}

/* The same as what is there, but empty. */
static struct cell empty(int look)
{
    return (struct cell){ .kind = EMPTY, .shows = EMPTY,
                          .look = (unsigned char)look };
}

/* ---- what can be done --------------------------------------------------- */

int sheet_put(struct sheet *s, int row, int column, struct cell *new)
{
    struct area a = { row, column, row, column };
    if (!begin(s)) {
        sheet_lose(s, new);
        return 0;
    }
    return finish(s, set(s, row, column, new), &a);
}

static int clear(struct sheet *s, const struct area *a)
{
    int row = a->top, column = a->left;
    const struct cell *c;
    for (; (c = sheet_next(s, a, &row, &column)); column++) {
        struct cell new = empty(c->look);
        if (c->kind != EMPTY && !set(s, row, column, &new))
            return 0;
    }
    return 1;
}

int sheet_clear(struct sheet *s, const struct area *a)
{
    return begin(s) && finish(s, clear(s, a), a);
}

/* Only some bits of a cell's look change. */
static int set_look(struct sheet *s, int row, int column, int mask, int look)
{
    const struct cell *c = sheet_cell(s, row, column);
    int now = sheet_look(s, row, column), then = (now & ~mask) | look;
    struct cell new = empty(then);
    if (then == now)
        return 1;
    return c && c->kind != EMPTY ? set_value(s, LOOK, row, column, then)
                                 : set(s, row, column, &new);
}

int sheet_set_look(struct sheet *s, const struct area *a, int mask, int look)
{
    int lines = WHOLE_COLUMNS(a) ? a->right - a->left + 1 :
                WHOLE_ROWS(a) ? a->bottom - a->top + 1 : 0;
    int row = a->top, column = a->left, ok = 1;
    if (!begin(s))
        return 0;
    for (int i = 0; ok && i < lines; i++) {
        int in_rows = !WHOLE_COLUMNS(a), at = (in_rows ? row : column) + i;
        int now = !in_rows ? s->looks[at] : at < s->count ? s->rows[at].look
                                                          : 0;
        if ((now & mask) != look)
            ok = (!in_rows || reserve(s, at, 0)) &&
                 set_value(s, in_rows ? ROW_LOOK : COLUMN_LOOK,
                           in_rows ? at : -1, in_rows ? -1 : at,
                           (now & ~mask) | look);
    }
    if (lines) {                /* the others look as the line says */
        for (; ok && sheet_next(s, a, &row, &column); column++)
            ok = set_look(s, row, column, mask, look);
    } else {
        for (; ok && row <= a->bottom; row++)
            for (column = a->left; ok && column <= a->right; column++)
                ok = set_look(s, row, column, mask, look);
    }
    return finish(s, ok, a);
}

int sheet_set_widths(struct sheet *s, int left, int right, int width)
{
    struct area a = { 0, left, ROWS - 1, right };
    int ok = 1;
    if (!begin(s))
        return 0;
    for (int i = left; ok && i <= right; i++)
        if (s->widths[i] != width)
            ok = set_value(s, WIDTH, -1, i, width);
    return finish(s, ok, &a);
}

/* A copy of one cell in another place, or if there is none, nothing. */
static int fill_cell(struct sheet *s, int from_row, int from_column, int row,
                     int column)
{
    const struct cell *c = sheet_cell(s, from_row, from_column);
    struct cell new = empty(usual_look(s, from_row, from_column));
    struct shift how = { .how = COPIED, .rows = row - from_row,
                         .columns = column - from_column };
    if (c && !copy_cell(s, c, &new))
        return 0;
    if (new.kind == FORMULA)
        formula_shift(new.formula, &how);
    return set(s, row, column, &new);
}

int sheet_fill(struct sheet *s, const struct area *a, int down)
{
    struct area used = sheet_used(s), to = *a;
    int ok = 1;
    if (WHOLE_COLUMNS(a))
        to.bottom = used.bottom;
    if (WHOLE_ROWS(a))
        to.right = used.right;
    int first = down ? to.top : to.left, last = down ? to.bottom : to.right;
    if (first == last && first > 0)
        first--;
    if (!begin(s))
        return 0;
    for (int i = first + 1; ok && i <= last; i++) {
        if (down)
            for (int k = to.left; ok && k <= to.right; k++)
                ok = fill_cell(s, first, k, i, k);
        else
            for (int k = to.top; ok && k <= to.bottom; k++)
                ok = fill_cell(s, k, first, k, i);
    }
    return finish(s, ok, a);
}

/* ---- sorting ------------------------------------------------------------ */

static unsigned small_letter(const char **s)
{
    uint32_t c;
    int n = utf8_get(*s, 4, &c);
    if (n == 0) {                       /* the end, or not UTF-8 */
        c = (unsigned char)**s;
        n = c != 0;
    }
    *s += n;
    return utf8_small(c);
}

int compare_texts(const char *a, const char *b)
{
    unsigned c, d;
    do {
        c = small_letter(&a);
        d = small_letter(&b);
    } while (c == d && c);
    return (int)c - (int)d;
}

/* Numbers come first, and empty cells last. */
static int place_of(const struct cell *c)
{
    int kind = c ? c->shows : EMPTY;
    return kind == NUMBER || kind == PERCENT ? 0 : kind == TEXT ? 1 :
           kind == LOGICAL ? 2 : kind == MISTAKE ? 3 : 4;
}

struct sorting {
    const struct sheet *s;
    const struct area *a;
    int column, down;
};

/* Does row i come after row k? */
static int is_after(const struct sorting *o, int i, int k)
{
    const struct cell *a = sheet_cell(o->s, o->a->top + i, o->column);
    const struct cell *b = sheet_cell(o->s, o->a->top + k, o->column);
    int order = place_of(a) - place_of(b), same = 0;
    if (order)
        return order > 0;
    if (a && a->shows == TEXT)
        same = compare_texts(cell_string(a), cell_string(b));
    else if (a && a->shows != EMPTY)
        same = a->number < b->number ? -1 : a->number > b->number;
    return same ? (o->down ? same < 0 : same > 0) : i > k;
}

/* The last one of them is at the top of the heap, until it gets to its
 * place. */
static void sort(const struct sorting *o, unsigned short *list, int n)
{
    for (int start = n / 2 - 1, end = n; end > 1; start--) {
        unsigned short moving;
        int at = max(start, 0), child;
        if (start < 0) {
            moving = list[--end];
            list[end] = list[0];
        } else {
            moving = list[at];
        }
        for (; (child = 2 * at + 1) < end; at = child) {
            if (child + 1 < end && is_after(o, list[child + 1], list[child]))
                child++;
            if (!is_after(o, list[child], moving))
                break;
            list[at] = list[child];
        }
        list[at] = moving;
    }
}

static int count_between(const struct row *r, const struct area *a)
{
    return place_in(r, a->right + 1) - place_in(r, a->left);
}

/* A formula that would lose something on its way there and back again loses it
 * before, and the old one is kept. */
static int prepare(struct sheet *s, int row, int column,
                   const struct shift *how)
{
    const struct cell *c = sheet_cell(s, row, column);
    struct cell new;
    if (c->kind != FORMULA || !formula_prepare(c->formula, how, 0))
        return 1;
    if (!copy_cell(s, c, &new))
        return 0;
    formula_prepare(c->formula, how, new.formula);
    return set(s, row, column, &new);
}

int sheet_sort(struct sheet *s, const struct area *a, int column, int down)
{
    struct area used = sheet_used(s), to = *a;
    struct sorting how = { s, &to, column, down };
    int ok = 1;
    to.bottom = min(a->bottom, used.bottom);
    int n = to.bottom - to.top + 1, width = a->right - a->left + 1;
    int cells = (int)sizeof(struct order) + width * (int)sizeof(struct cell);
    if (n < 2)
        return 1;
    if (!begin(s))
        return 0;
    struct change *c = add(s, ORDER, to.top, -1, cells + 2 * n);
    if (!c)
        return finish(s, 0, a);
    s->undo->changes = c->next;         /* it comes after the others */
    struct order *o = c->data;
    o->a = to;
    o->from = (unsigned short *)(void *)((char *)o + cells);
    for (int i = 0; i < n; i++)
        o->from[i] = (unsigned short)i;
    sort(&how, o->from, n);

    int moves = 0;
    for (int i = 0; ok && i < n; i++) {
        int from = o->from[i], row = to.top + from, at = to.left;
        struct area line = { row, to.left, row, to.right };
        struct shift by = { .how = COPIED, .rows = i - from };
        moves |= i != from;
        ok = reserve(s, to.top + i, s->rows[to.top + i].count +
                     count_between(&s->rows[row], &to) -
                     count_between(&s->rows[to.top + i], &to));
        for (; ok && sheet_next(s, &line, &row, &at); at++)
            ok = prepare(s, row, at, &by);
    }
    if (ok && moves) {
        c->next = s->undo->changes;
        s->undo->changes = c;
        do_change(s, c);
    } else {
        lose_change(s, c);
    }
    return finish(s, ok, &to);
}

/* ---- rows and columns that come and go ---------------------------------- */

int sheet_has_room(const struct sheet *s, int in_rows, int n)
{
    struct area used = sheet_used(s);
    return in_rows ? used.bottom + n < ROWS : used.right + n < COLUMNS;
}

static int prepare_all(struct sheet *s, const struct shift *how)
{
    int row = 0, column = 0, ok = 1;
    struct area a = { 0, 0, ROWS - 1, COLUMNS - 1 };
    for (; ok && sheet_next(s, &a, &row, &column); column++)
        ok = (how->how == MOVED_ROWS && how->by < 0 && row >= how->at &&
              row < how->at - how->by) || prepare(s, row, column, how);
    return ok;
}

/* The change itself: n is less than 0 for lines that go. */
static int move_lines(struct sheet *s, int in_rows, int at, int n)
{
    struct shift how = { .how = in_rows ? MOVED_ROWS : MOVED_COLUMNS,
                         .at = at, .by = n };
    int many = max(n, -n);
    if (!prepare_all(s, &how) ||
        !reserve_rows(s, min(s->count + max(n, 0), ROWS)))
        return 0;
    struct change *c = add(s, n > 0 ? LINES_IN : LINES_OUT, in_rows ? at : -1,
                           in_rows ? -1 : at, in_rows ?
                           many * (int)sizeof(struct row) :
                           (int)sizeof(struct columns));
    if (!c)
        return 0;
    c->n = many;
    if (!in_rows) {
        struct columns *new = c->data;
        int from = at + max(-n, 0), to = at + max(n, 0);
        int left = COLUMNS - max(from, to);
        memcpy(new->widths, s->widths, (size_t)at * 2);
        memcpy(new->looks, s->looks, (size_t)at);
        memcpy(new->widths + to, s->widths + from, (size_t)left * 2);
        memcpy(new->looks + to, s->looks + from, (size_t)left);
        /* A new one is as wide as the one before it. */
        for (int i = at; i < to && at > 0; i++)
            new->widths[i] = s->widths[at - 1];
    }
    do_change(s, c);
    return 1;
}

/* New cells look like those on both sides: numbers as in the one before, and
 * else in the next one, but bold only if both are. */
static int look_between(struct sheet *s, int in_rows, int at, int n)
{
    struct area used = sheet_used(s);
    int ok = 1, last = in_rows ? used.right : used.bottom;
    int next = min(at + n, (in_rows ? ROWS : COLUMNS) - 1);
    for (int i = at; at > 0 && ok && i < at + n; i++) {
        for (int k = 0; ok && k <= last; k++) {
            int a = in_rows ? sheet_look(s, at - 1, k)
                            : sheet_look(s, k, at - 1);
            int b = in_rows ? sheet_look(s, next, k) : sheet_look(s, k, next);
            int look = (a & NUMBER_LOOK ? a : b) & NUMBER_LOOK;
            look |= a & b & IS_BOLD;
            ok = set_look(s, in_rows ? i : k, in_rows ? k : i,
                          NUMBER_LOOK | IS_BOLD, look);
        }
    }
    return ok;
}

static struct area lines(int in_rows, int at, int n)
{
    return in_rows ? (struct area){ at, 0, at + n - 1, COLUMNS - 1 }
                   : (struct area){ 0, at, ROWS - 1, at + n - 1 };
}

static int take_out(struct sheet *s, const struct area *a)
{
    int row = a->top, column = a->left, ok = 1;
    for (; ok && sheet_next(s, a, &row, &column); column++) {
        struct cell none = { .kind = NOTHING };
        ok = set(s, row, column, &none);
    }
    return ok;
}

/* Rows come and go with all that is in them. From columns that are pushed out
 * at the end, or go, it is taken before. */
static int insert_or_delete(struct sheet *s, int in_rows, int at, int n)
{
    struct area a = lines(in_rows, at, max(n, -n));
    struct area out = n > 0 ? lines(in_rows, COLUMNS - n, n) : a;
    return begin(s) && finish(s, (in_rows || take_out(s, &out)) &&
                              move_lines(s, in_rows, at, n) &&
                              (n < 0 || look_between(s, in_rows, at, n)), &a);
}

int sheet_insert(struct sheet *s, int in_rows, int at, int n)
{
    return insert_or_delete(s, in_rows, at, n);
}

int sheet_delete(struct sheet *s, int in_rows, int at, int n)
{
    return insert_or_delete(s, in_rows, at, -n);
}

/* ---- copying ------------------------------------------------------------ */

struct sheet *sheet_copy(const struct sheet *s, const struct area *a)
{
    struct sheet *copy = sheet_new();
    int row = a->top, column = a->left;
    const struct cell *c;
    for (; copy && (c = sheet_next(s, a, &row, &column)); column++) {
        struct cell new;
        if (!copy_cell(copy, c, &new) ||
            !sheet_add(copy, row - a->top, column - a->left, &new)) {
            sheet_free(copy);
            copy = 0;
        }
    }
    return copy;
}

/* All formulas that use what was cut follow it to its new place. */
static int follow(struct sheet *s, const struct shift *how)
{
    struct area a = { 0, 0, ROWS - 1, COLUMNS - 1 };
    int row = 0, column = 0;
    const struct cell *c;
    for (; (c = sheet_next(s, &a, &row, &column)); column++) {
        struct cell new;
        if (c->kind != FORMULA)
            continue;
        if (!copy_cell(s, c, &new))
            return 0;
        if (!formula_shift(new.formula, how))
            sheet_lose(s, &new);
        else if (!set(s, row, column, &new))
            return 0;
    }
    return 1;
}

int sheet_paste(struct sheet *s, const struct copied *c, const struct area *to)
{
    int height = c->from.bottom - c->from.top + 1;
    int width = c->from.right - c->from.left + 1, ok = 1;
    struct shift how = { .how = c->is_cut ? TAKEN : COPIED, .from = c->from };
    if (!begin(s))
        return 0;
    how.rows = to->top - c->from.top;
    how.columns = to->left - c->from.left;
    if (c->cut_from == s)
        ok = follow(s, &how);
    for (int row = to->top; ok && row <= to->bottom; row++) {
        for (int i = to->left; ok && i <= to->right; i++) {
            int up = (row - to->top) % height, left = (i - to->left) % width;
            const struct cell *from = sheet_cell(c->cells, up, left);
            struct cell new = empty(0);
            if (from && !copy_cell(s, from, &new)) {
                ok = 0;
                break;
            }
            if (c->is_plain)
                new.look = (unsigned char)sheet_look(s, row, i);
            how.rows = row - up - c->from.top;
            how.columns = i - left - c->from.left;
            if (new.kind == FORMULA)
                formula_shift(new.formula, &how);
            ok = set(s, row, i, &new);
        }
    }
    return finish(s, ok, to);
}

/* ---- the way back ------------------------------------------------------- */

static void go(struct sheet *s, struct step **from, struct step **to,
               struct area *changed)
{
    struct step *step = *from;
    *from = step->older;
    turn(s, step);
    step->older = *to;
    *to = step;
    *changed = step->where;
}

void sheet_undo(struct sheet *s, struct area *changed)
{
    go(s, &s->undo, &s->redo, changed);
}

void sheet_redo(struct sheet *s, struct area *changed)
{
    go(s, &s->redo, &s->undo, changed);
}

/* ---- the start and the end ---------------------------------------------- */

struct sheet *sheet_new(void)
{
    struct sheet *s = malloc(sizeof(*s));
    if (!s)
        return 0;
    memset(s, 0, sizeof(*s));
    s->round = 1;
    return s;
}

void sheet_free(struct sheet *s)
{
    while (s->pool.slabs) {
        struct slab *next = s->pool.slabs->next;
        free(s->pool.slabs);
        s->pool.slabs = next;
    }
    while (s->pool.large) {
        struct large *next = s->pool.large->next;
        free(s->pool.large);
        s->pool.large = next;
    }
    free(s->rows);
    free(s);
}
