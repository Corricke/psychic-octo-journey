#include "inside.h"

/* The picture and the mouse. The host draws, but only gets numbers with which
 * nothing can go wrong. */

#define FAR 5000                /* nothing is so far out */

/* ---- numbers for the host ----------------------------------------------- */

/* The nearest whole number, or the largest there is. */
static int nearest(const union number *n)
{
    union number half;
    if (is_whole(n))
        return n->w.i;
    set_number(&half, n->d + 0.5);
    return whole_part(&half);
}

static int near(int v)
{
    return min(max(v, -FAR), FAR);
}

static int draw(struct basic *b, struct basic_shape *shape, int cost)
{
    const char *wrong;
    shape->color = b->color;
    shape->pen = b->pen;
    wrong = b->host.draw(b->host.data, shape);
    if (wrong)
        stop(b, "%s", wrong);
    return cost;
}

/* What a box has from this place on in one direction: with a size less than
 * 0, it goes the other way. 0 if there is nothing. */
static int side(int *from, int size)
{
    long long low = *from, high = low + size;
    if (size < 0) {
        low = high;
        high = *from;
    }
    low = low < -FAR ? -FAR : low;
    high = high > FAR ? FAR : high;
    if (low >= high)
        return 0;
    *from = (int)low;
    return (int)(high - low);
}

/* ---- lines -------------------------------------------------------------- */

/* Cut off what is further out than so many dots in one direction: p is the
 * line there, and q goes along. 0 if nothing is left. */
static int cut(double p[2], double q[2], double most)
{
    for (int end = 0; end < 2; end++) {
        double edge = p[end] < -most ? -most : most;
        if (fabs(p[end]) <= most)
            continue;
        if ((p[0] < -most && p[1] < -most) || (p[0] > most && p[1] > most))
            return 0;
        q[end] += (q[1 - end] - q[end]) * ((edge - p[end]) /
                                           (p[1 - end] - p[end]));
        p[end] = edge;
    }
    return 1;
}

static int line(struct basic *b, const struct step *s)
{
    double x[2] = { value_of(&b->numbers[s->a]),
                    value_of(&b->numbers[s[1].a]) };
    double y[2] = { value_of(&b->numbers[s->b]),
                    value_of(&b->numbers[s[1].b]) };
    struct basic_shape shape = { .kind = BASIC_LINE };
    int *const to[4] = { &shape.x, &shape.x2, &shape.y, &shape.y2 };
    const double most = 1000;

    for (int i = 0; i < 2; i++) {       /* so that no difference is too big */
        x[i] = fabs(x[i]) > 1e9 ? (x[i] < 0 ? -1e9 : 1e9) : x[i];
        y[i] = fabs(y[i]) > 1e9 ? (y[i] < 0 ? -1e9 : 1e9) : y[i];
    }
    if (!cut(x, y, most) || !cut(y, x, most))
        return 10;
    for (int i = 0; i < 4; i++) {
        union number n;
        set_number(&n, i < 2 ? x[i] : y[i - 2]);
        *to[i] = nearest(&n);
    }
    int width = max(shape.x, shape.x2) - min(shape.x, shape.x2);
    int height = max(shape.y, shape.y2) - min(shape.y, shape.y2);
    return draw(b, &shape, 20 + max(width, height) * (b->pen + 2) / 4);
}

/* ---- boxes and what is round -------------------------------------------- */

static int box(struct basic *b, int kind, int x, int y, int w, int h)
{
    struct basic_shape shape = { .kind = kind, .x = x, .y = y };
    shape.w = side(&shape.x, w);
    shape.h = side(&shape.y, h);
    if (!shape.w || !shape.h)
        return 10;
    return draw(b, &shape, 20 + shape.h * (shape.w / 32 + 4) / 32);
}

/* How far a large oval goes to both sides from its middle, in the row that is
 * so far above or below that. Less than 0 if it isn't there. */
static double half_width(double w, double h, double away)
{
    double part = w > 0 && h > 0 ? 2 * away / h : 1;
    return fabs(part) < 1 ? w / 2 * sqrt(1 - part * part) : -1;
}

/* All dots of a row from here up to there, whose middle is inside. */
static void row_part(struct basic *b, int y, double from, double to)
{
    if (to <= 0 || from >= b->width)
        return;
    int left = from <= 0 ? 0 : (int)ceil(from - 0.5);
    int right = to >= b->width ? b->width : (int)ceil(to - 0.5);
    box(b, BASIC_FILLBOX, left, y, max(right - left, 0), 1);
}

/* No host has to draw an oval that is larger than any picture: it gets that as
 * parts of rows. */
#define LARGEST 512

static int oval(struct basic *b, int filled, double x, double y, double w,
                double h)
{
    struct basic_shape shape = { .kind = filled ? BASIC_FILLOVAL
                                                : BASIC_OVAL };
    if (w < 1 || h < 1 || x >= b->width || y >= b->height || x + w <= 0 ||
        y + h <= 0)
        return 10;
    if (w <= LARGEST && h <= LARGEST) {
        shape.x = (int)x;
        shape.y = (int)y;
        shape.w = (int)w;
        shape.h = (int)h;
        return draw(b, &shape, 20 + shape.w * shape.h / 32);
    }

    double middle = x + w / 2;
    int first = y > 0 ? (int)y : 0;
    int last = y + h < b->height ? (int)(y + h) : b->height;
    for (int i = first; i < last; i++) {
        double away = i + 0.5 - (y + h / 2);
        double outer = half_width(w, h, away);
        double inner = filled ? -1 : half_width(w - 2 * b->pen,
                                                h - 2 * b->pen, away);
        /* It has to join up with the row further out. */
        double next = half_width(w, h, fabs(away) + 1);
        inner = next >= 0 && next < inner ? next : inner;
        if (inner < 0) {
            row_part(b, i, middle - outer, middle + outer);
        } else {
            row_part(b, i, middle - outer, middle - inner);
            row_part(b, i, middle + inner, middle + outer);
        }
    }
    return 5000;
}

/* ---- all of them -------------------------------------------------------- */

static int window(struct basic *b, int w, int h)
{
    const char *wrong;
    if (w < BASIC_MIN || w > BASIC_MAX_W || h < BASIC_MIN || h > BASIC_MAX_H)
        return stop(b, "WINDOW goes from %d, %d to %d, %d.", BASIC_MIN,
                    BASIC_MIN, BASIC_MAX_W, BASIC_MAX_H);
    wrong = b->host.window(b->host.data, w, h);
    if (wrong)
        return stop(b, "%s", wrong);
    b->width = w;
    b->height = h;
    b->column = 0;
    return 1000;
}

/* TEXT and PICTURE: with the text on the stack. */
static int with_text(struct basic *b, const struct step *s, int x, int y)
{
    struct text *text = b->stack[b->top - 1];
    struct basic_shape shape = {
        .kind = s->op == DO_TEXT ? BASIC_TEXT : BASIC_PICTURE,
        .x = near(x), .y = near(y),
        .text = chars_in(text), .n = bytes_of(text)
    };
    int font = whole_part(&b->numbers[s[1].a]), cost = 1000;
    if (s->op == DO_TEXT) {
        if (font < 0 || font > 1)
            return stop(b, "TEXT has only the fonts 0 and 1.");
        shape.large = font;
        /* More than that is out at the right. */
        shape.n = min(shape.n, byte_of_char(text, 2500));
        cost = 20 + shape.n * 4;
    }
    if (shape.n && shape.x == x && shape.y == y)
        draw(b, &shape, 0);
    release(b, b->stack[--b->top]);
    return cost;
}

static int look(struct basic *b, const struct step *s, int x, int y)
{
    int v = 0;
    switch (s->op) {
    case DO_POINT:
        if (x >= 0 && x < b->width && y >= 0 && y < b->height)
            v = b->host.point(b->host.data, x, y) != 0;
        break;
    case DO_WIDTH:  v = b->width; break;
    case DO_HEIGHT: v = b->height; break;
    case DO_MOUSEX: v = b->host.mouse(b->host.data, BASIC_X); break;
    case DO_MOUSEY: v = b->host.mouse(b->host.data, BASIC_Y); break;
    case DO_MOUSEB: v = b->host.mouse(b->host.data, BASIC_BUTTON) != 0;
    }
    set_whole(&b->numbers[s->c], v);
    return 3;
}

int do_picture(struct basic *b, const struct step *s)
{
    /* The first two numbers, and for some there are others. */
    int x = nearest(&b->numbers[s->a]), y = nearest(&b->numbers[s->b]);
    int w = 0, h = 0;
    struct basic_shape shape = { .kind = BASIC_PAINT, .x = x, .y = y };
    if (s[1].op == DO_MORE) {
        w = nearest(&b->numbers[s[1].a]);
        h = nearest(&b->numbers[s[1].b]);
    }
    switch (s->op) {
    case DO_WINDOW:
        return window(b, x, y);
    case DO_COLOR:
        if (x < 0 || x > 15)
            return stop(b, "COLOR goes from 0 to 15.");
        b->color = x;
        return 1;
    case DO_PEN:
        if (x < 1 || x > 16)
            return stop(b, "PEN goes from 1 to 16.");
        b->pen = x;
        return 1;
    case DO_PLOT:
        if (x < 0 || x >= b->width || y < 0 || y >= b->height)
            return 5;
        return box(b, BASIC_FILLBOX, x, y, 1, 1);
    case DO_LINE:
        return line(b, s);
    case DO_BOX:
        return box(b, BASIC_BOX, x, y, w, h);
    case DO_FILLBOX:
        return box(b, BASIC_FILLBOX, x, y, w, h);
    case DO_CIRCLE:
    case DO_FILLCIRCLE:
        return w < 0 ? 5 : oval(b, s->op == DO_FILLCIRCLE, (double)x - w,
                                (double)y - w, 2.0 * w + 1, 2.0 * w + 1);
    case DO_OVAL:
    case DO_FILLOVAL:
        return oval(b, s->op == DO_FILLOVAL, w < 0 ? (double)x + w : x,
                    h < 0 ? (double)y + h : y, fabs(w), fabs(h));
    case DO_PAINT:
        if (x < 0 || x >= b->width || y < 0 || y >= b->height)
            return 5;
        return draw(b, &shape, 5000);
    case DO_TEXT:
    case DO_PICTURE:
        return with_text(b, s, x, y);
    }
    return look(b, s, x, y);
}
