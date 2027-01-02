#include "bmp.h"
#include "canvas.h"
#include "paper.h"
#include "print.h"

/* Paint: black and white pictures. The dots and the way back to earlier ones
 * are in canvas.c, files in bmp.c, and Save and its questions in paper.c. */

/* In the window: the tools at the left, the picture beside them, and below
 * both the patterns. One line lies between two neighbours. */
#define TOOLS_W   49            /* two tools side by side */
#define TOOL_W    24
#define TOOL_H    22
#define PENS_Y    (7 * (TOOL_H + 1))
#define VIEW_X    (TOOLS_W + 1)
#define VIEW_W    384           /* also the size of a new picture */
#define VIEW_H    256
#define PATTERN_Y (VIEW_H + 1)
#define PATTERN_W 23
#define WIDTH     (VIEW_X + VIEW_W)
#define HEIGHT    (PATTERN_Y + PATTERN_W)

/* Zoom shows each dot as a square of 8 dots, and part of the picture in its
 * own size below the pens, which take less room then. */
#define ZOOM      3             /* 1 << ZOOM is 8 */
#define SMALL_Y   (PENS_Y + 60)

/* In the order of their icons in art.h. */
enum tool {
    SELECT, HAND, PENCIL, BRUSH, SPRAY, ERASER, LINE, FILL, WRITE, MAGNIFY,
    BOX, FULL_BOX, OVAL, FULL_OVAL, TOOLS
};

#define PENS 4
static const int pens[PENS] = { 1, 2, 4, 8 };
static const int fonts[] = { SYSTEM, SMALL };

#define SPRAY_R   10
#define TEXT_MOST 4000          /* bytes, more than fills a new picture */

struct paint {
    struct paper paper;
    struct canvas canvas;
    enum tool tool;
    int pen, font, pattern;     /* their places in the lists */
    int zoom;                   /* 0 or ZOOM */
    int x, y;                   /* the dot at the upper left of the window;
                                 * negative if the picture is smaller */
    /* What is selected; w is 0 if nothing is. If it has been moved, it is up
     * in the air until it is let go: the dots under it aren't lost, but the
     * place that it was taken from is white. */
    struct rect selected, hole;
    struct bitmap lifted;       /* words is null if it isn't in the air */
    int marched;                /* how far the dashes around it have moved */
    /* What is being typed, and where its first line begins. */
    int writing, text_x, text_y, length;
    char text[TEXT_MOST];
    struct rect caret;          /* behind it */
};

struct dot {
    int x, y;
};

static const struct rect nowhere;
static const struct rect view = { VIEW_X, 0, VIEW_W, VIEW_H };

/* ---- where things are --------------------------------------------------- */

static struct rect tool_place(int i)
{
    return (struct rect){ i % 2 * (TOOL_W + 1), i / 2 * (TOOL_H + 1), TOOL_W,
                          TOOL_H };
}

/* The pens, or the fonts while there is something to write. */
static int pen_count(const struct paint *p)
{
    return p->tool == WRITE ? 2 : PENS;
}

/* The one in use, or -1 if the tool has nothing to do with them. */
static int chosen_pen(const struct paint *p)
{
    switch (p->tool) {
    case WRITE:
        return p->font;
    case SELECT:
    case HAND:
    case PENCIL:
    case SPRAY:
    case FILL:
    case MAGNIFY:
        return -1;
    default:
        return p->pen;
    }
}

static struct rect pen_place(const struct paint *p, int i)
{
    int all = p->zoom ? SMALL_Y : VIEW_H + 1;
    int h = (all - PENS_Y) / pen_count(p);
    return (struct rect){ 0, PENS_Y + i * h, TOOLS_W, h - 1 };
}

static struct rect pattern_place(int i)
{
    return (struct rect){ VIEW_X + i * (PATTERN_W + 1), PATTERN_Y,
                          i == PATTERNS - 1 ? PATTERN_W + 1 : PATTERN_W,
                          PATTERN_W };
}

/* From the window to the picture, and back. */
static struct dot dot_at(const struct paint *p, int x, int y)
{
    return (struct dot){ ((x - VIEW_X) >> p->zoom) + p->x,
                         (y >> p->zoom) + p->y };
}

static struct rect in_window(const struct paint *p, const struct rect *r)
{
    int size = 1 << p->zoom;
    return (struct rect){ VIEW_X + (r->x - p->x) * size, (r->y - p->y) * size,
                          r->w * size, r->h * size };
}

static struct rect all_of(const struct paint *p)
{
    return (struct rect){ 0, 0, p->canvas.dots.w, p->canvas.dots.h };
}

/* The part of the picture that is in the window. */
static struct rect shown(const struct paint *p)
{
    return (struct rect){ p->x, p->y, VIEW_W >> p->zoom, VIEW_H >> p->zoom };
}

/* With both dots in it. */
static struct rect between(struct dot a, struct dot b)
{
    return (struct rect){ min(a.x, b.x), min(a.y, b.y),
                          max(a.x, b.x) - min(a.x, b.x) + 1,
                          max(a.y, b.y) - min(a.y, b.y) + 1 };
}

/* ---- drawing the window ------------------------------------------------- */

static void draw_tools(const struct paint *p)
{
    fill(TOOLS_W, 0, 1, VIEW_H, BLACK);
    fill(TOOL_W, 0, 1, PENS_Y, BLACK);
    for (int i = 0; i < TOOLS; i++) {
        const struct picture *icon = &art[SELECT_TOOL + i];
        struct rect r = tool_place(i);
        draw_picture(icon, r.x + (r.w - icon->w) / 2,
                     r.y + (r.h - icon->h) / 2, 0);
        fill(r.x, r.y + r.h, r.w, 1, BLACK);
        if (i == (int)p->tool)
            fill(r.x, r.y, r.w, r.h, INVERTED);
    }

    int chosen = chosen_pen(p), color = chosen < 0 ? GREY : BLACK;
    for (int i = 0; i < pen_count(p); i++) {
        struct rect r = pen_place(p, i);
        int middle = r.y + r.h / 2, size = pens[i];
        if (p->tool == WRITE) {
            draw_text(fonts[i], 18, middle - line_height(fonts[i]) / 2, "Abc",
                      BLACK);
        } else if (p->tool == ERASER) {
            size = erasers[i];
            frame(30 - size / 2, middle - size / 2, size, size);
        } else {
            fill(18, middle - size / 2, 24, size, color);
        }
        fill(0, r.y + r.h, r.w, 1, BLACK);
        if (i == chosen)
            draw_text(SYSTEM, 5, middle - 8, "✓", BLACK);
    }
}

static void draw_patterns(const struct paint *p)
{
    fill(0, VIEW_H, WIDTH, 1, BLACK);
    fill(0, PATTERN_Y, TOOLS_W, PATTERN_W, PATTERN + p->pattern);
    for (int i = 0; i < PATTERNS; i++) {
        struct rect r = pattern_place(i);
        fill(r.x - 1, r.y, 1, r.h, BLACK);
        fill(r.x, r.y, r.w, r.h, PATTERN + i);
    }
}

/* Each dot 8 times as large, with a white line to the next. */
static void draw_large(const struct paint *p)
{
    const struct bitmap *b = &p->canvas.dots;
    int right = min(p->x + (VIEW_W >> ZOOM), b->w);
    int bottom = min(p->y + (VIEW_H >> ZOOM), b->h);
    for (int y = max(p->y, 0); y < bottom; y++) {
        int top = (y - p->y) << ZOOM;
        if (!is_seen(VIEW_X, top, VIEW_W, 8))
            continue;
        for (int x = max(p->x, 0); x < right; x++)
            if (dot(b, x, y))
                fill(VIEW_X + ((x - p->x) << ZOOM), top, 7, 7, BLACK);
    }
}

/* The same part as it really is. */
static void draw_small(const struct paint *p)
{
    struct rect r = { 0, SMALL_Y, TOOLS_W, VIEW_H - SMALL_Y };
    struct rect before = clip_to(&r), all = all_of(p);
    int x = TOOLS_W / 2 - (VIEW_W >> ZOOM) / 2 - p->x;
    int y = SMALL_Y + r.h / 2 - (VIEW_H >> ZOOM) / 2 - p->y;
    fill(r.x, r.y, r.w, r.h, GREY);
    frame(x - 1, y - 1, all.w + 2, all.h + 2);
    draw_bitmap(&p->canvas.dots, x, y);
    clip_back(&before);
}

static void draw_dashes(int x, int y, int step_x, int step_y, int n,
                        int marched)
{
    for (int i = 0; i < n; i++)
        fill(x + i * step_x, y + i * step_y, 1, 1,
             (i - marched) & 4 ? WHITE : BLACK);
}

/* On its outermost dots, so that it is seen even around the whole picture. */
static void draw_selection(const struct paint *p)
{
    struct rect r = in_window(p, &p->selected);
    int right = r.x + r.w - 1, bottom = r.y + r.h - 1;
    draw_dashes(r.x, r.y, 1, 0, r.w, p->marched);
    draw_dashes(right, r.y, 0, 1, r.h, p->marched);
    draw_dashes(right, bottom, -1, 0, r.w, p->marched);
    draw_dashes(r.x, bottom, 0, -1, r.h, p->marched);
}

static void draw_view(const struct window *w, const struct paint *p)
{
    struct rect before = clip_to(&view), all = all_of(p);
    struct rect r = in_window(p, &all);
    if (r.w < VIEW_W || r.h < VIEW_H) {
        fill(view.x, view.y, view.w, view.h, GREY);
        frame(r.x - 1, r.y - 1, r.w + 2, r.h + 2);
        fill(r.x, r.y, r.w, r.h, WHITE);
    }
    if (p->zoom)
        draw_large(p);
    else
        draw_bitmap(&p->canvas.dots, r.x, r.y);
    if (p->selected.w)
        draw_selection(p);
    if (p->writing && caret && w == active) {
        struct rect c = in_window(p, &p->caret);
        fill(c.x, c.y, c.w, c.h, BLACK);
    }
    clip_back(&before);
}

static void draw(struct window *w)
{
    const struct paint *p = w->data;
    if (is_seen(view.x, view.y, view.w, view.h))
        draw_view(w, p);
    if (is_seen(0, 0, VIEW_X, VIEW_H))
        draw_tools(p);
    if (p->zoom && is_seen(0, SMALL_Y, TOOLS_W, VIEW_H - SMALL_Y))
        draw_small(p);
    if (is_seen(0, VIEW_H, WIDTH, HEIGHT - VIEW_H))
        draw_patterns(p);
}

/* On paper, with a dot for each, or smaller if it doesn't fit. */
static int draw_page(struct window *w, int page)
{
    const struct bitmap *b = &((struct paint *)w->data)->canvas.dots;
    if (page == 0)
        draw_bitmap(b, (max(b->w, PAPER_W) - b->w) / 2, 0);
    return page == 0;
}

static int print(struct window *w, struct printing *p)
{
    const struct paint *paint = w->data;
    paper_prints(&paint->paper, "picture", p);
    p->draw = draw_page;
    p->width = max(paint->canvas.dots.w, PAPER_W);
    p->height = max(paint->canvas.dots.h, PAPER_H);
    return 1;
}

/* This part of the picture has changed. */
static void show(struct window *w, struct rect r)
{
    const struct paint *p = w->data;
    r = in_window(p, &r);
    r = common(&r, &view);
    if (r.w <= 0 || r.h <= 0)
        return;
    redraw_part(w, r.x, r.y, r.w, r.h);
    if (p->zoom)
        redraw_part(w, 0, SMALL_Y, TOOLS_W, VIEW_H - SMALL_Y);
}

static void show_caret(struct window *w)
{
    const struct paint *p = w->data;
    if (p->writing)
        show(w, p->caret);
}

/* ---- changing the picture ----------------------------------------------- */

/* What is drawn there next belongs to this step. */
static void touch(struct window *w, struct rect r)
{
    struct paint *p = w->data;
    canvas_touch(&p->canvas, &r);
    show(w, r);
}

/* From now on, draw into the picture, but only where it can be seen. */
static void draw_shown(const struct paint *p)
{
    struct rect r = shown(p);
    draw_into(&p->canvas.dots);
    clip_to(&r);
}

static void drop_step(struct window *w)
{
    struct paint *p = w->data;
    show(w, canvas_take_back(&p->canvas));
}

/* A step has ended. */
static void end_step(struct window *w)
{
    struct paint *p = w->data;
    if (!canvas_done(&p->canvas)) {
        if (ask(CAUTION, "There isn't enough memory to undo this later. "
                "Go on?", "Go On|Cancel") == 0)
            canvas_keep(&p->canvas);
        else
            drop_step(w);
    }
    paper_title(&p->paper);
}

/* What is being typed, or was moved, is a part of the picture now. */
static void let_go(struct window *w)
{
    struct paint *p = w->data;
    show_caret(w);
    show(w, p->selected);
    p->writing = p->length = 0;
    p->selected = p->hole = nowhere;
    free(p->lifted.words);
    p->lifted.words = 0;
    end_step(w);
}

static void no_room(void)
{
    ask(CAUTION, "There isn't enough memory for this.", "OK");
}

/* ---- the part of the picture that is shown ------------------------------ */

/* Where it begins, in one direction. A smaller picture is in the middle. */
static int begin_at(int wanted, int size, int shown)
{
    return size < shown ? (size - shown) / 2 : limit(wanted, 0, size - shown);
}

static void look_at(struct window *w, int x, int y)
{
    struct paint *p = w->data;
    x = begin_at(x, p->canvas.dots.w, VIEW_W >> p->zoom);
    y = begin_at(y, p->canvas.dots.h, VIEW_H >> p->zoom);
    if (x != p->x || y != p->y)
        redraw(w);
    p->x = x;
    p->y = y;
}

static void look_around(struct window *w, int x, int y)
{
    struct rect r = shown(w->data);
    look_at(w, x - r.w / 2, y - r.h / 2);
}

static void set_zoom(struct window *w, int zoom, struct dot middle)
{
    struct paint *p = w->data;
    p->zoom = zoom;
    look_around(w, middle.x, middle.y);
    redraw(w);
}

static void zoom_out(struct window *w)
{
    set_zoom(w, 0, dot_at(w->data, VIEW_X + VIEW_W / 2, VIEW_H / 2));
}

/* Undo or Redo has changed this. If it isn't in the window, it is now. */
static void show_step(struct window *w, struct rect r)
{
    struct rect now = shown(w->data);
    if (!overlap(&r, &now))
        look_around(w, r.x + r.w / 2, r.y + r.h / 2);
    show(w, r);
}

/* ---- selecting and moving ----------------------------------------------- */

/* Take what is selected into the air. A copy stays there with `copy`. */
static int lift(struct window *w, int copy)
{
    struct paint *p = w->data;
    if (p->lifted.words) {
        if (copy) {             /* put one down, and go on with another */
            end_step(w);
            p->hole = nowhere;
        }
        return 1;
    }
    if (!new_bitmap(&p->lifted, p->selected.w, p->selected.h)) {
        no_room();
        return 0;
    }
    draw_into(&p->lifted);
    draw_bitmap(&p->canvas.dots, -p->selected.x, -p->selected.y);
    draw_into(0);
    p->hole = copy ? nowhere : p->selected;
    return 1;
}

/* It is in the air: show it here. Some of it always stays in the picture. */
static void hold_at(struct window *w, int x, int y)
{
    struct paint *p = w->data;
    struct rect *s = &p->selected, all = all_of(p);
    show(w, *s);
    drop_step(w);
    s->x = limit(x, min(4, s->w) - s->w, all.w - min(4, s->w));
    s->y = limit(y, min(4, s->h) - s->h, all.h - min(4, s->h));
    touch(w, p->hole);
    touch(w, *s);
    draw_into(&p->canvas.dots);
    fill(p->hole.x, p->hole.y, p->hole.w, p->hole.h, WHITE);
    draw_bitmap(&p->lifted, s->x, s->y);
    draw_into(0);
    paper_title(&p->paper);
}

static void delete_selected(struct window *w)
{
    struct paint *p = w->data;
    struct rect r = p->lifted.words ? p->hole : p->selected;
    if (p->lifted.words)
        drop_step(w);
    touch(w, r);
    draw_into(&p->canvas.dots);
    fill(r.x, r.y, r.w, r.h, WHITE);
    draw_into(0);
    let_go(w);
}

static void drag_selected(struct window *w, int x, int y, int mods)
{
    struct paint *p = w->data;
    struct dot start = dot_at(p, x, y);
    struct rect r = p->selected;
    int moved = 0, held = 1;
    while (held) {
        held = mouse_held(w, &x, &y);
        struct dot now = dot_at(p, x, y);
        if (!moved && (now.x != start.x || now.y != start.y)) {
            if (!lift(w, mods & (MOD_CTRL | MOD_ALT)))
                return;
            moved = 1;
        }
        if (moved)
            hold_at(w, r.x + now.x - start.x, r.y + now.y - start.y);
    }
}

/* The other corner of a square, on the side where `to` is. */
static struct dot square(struct dot from, struct dot to)
{
    int x = to.x - from.x, y = to.y - from.y;
    int side = max(x < 0 ? -x : x, y < 0 ? -y : y);
    return (struct dot){ from.x + (x < 0 ? -side : side),
                         from.y + (y < 0 ? -side : side) };
}

static void use_select(struct window *w, int x, int y, int mods)
{
    struct paint *p = w->data;
    struct dot start = dot_at(p, x, y);
    struct rect all = all_of(p);
    int held = 1;
    if (inside(&p->selected, start.x, start.y)) {
        drag_selected(w, x, y, mods);
        return;
    }
    let_go(w);
    start.x = limit(start.x, 0, all.w - 1);
    start.y = limit(start.y, 0, all.h - 1);
    while (held) {
        held = mouse_held(w, &x, &y);
        struct dot now = dot_at(p, x, y);
        struct rect r = between(start, mods & MOD_SHIFT ? square(start, now)
                                                        : now);
        r = common(&r, &all);
        show(w, p->selected);
        p->selected = r.w > 1 || r.h > 1 ? r : nowhere;
        show(w, p->selected);
    }
}

/* ---- writing ------------------------------------------------------------ */

/* The text is drawn anew with each letter, as another one may be gone or in
 * another line. */
static void show_text(struct window *w)
{
    struct paint *p = w->data;
    int font = fonts[p->font], height = line_height(font), y = p->text_y;
    int width = p->canvas.dots.w - 1 - p->text_x, at = 0;
    drop_step(w);
    for (;; y += height) {
        const char *line = p->text + at;
        int n = bytes_in_line(font, line, p->length - at, width);
        struct rect r = { p->text_x, y, bytes_width(font, line, n), height };
        touch(w, r);
        draw_into(&p->canvas.dots);
        draw_bytes(font, r.x, y, line, n, BLACK);
        draw_into(0);
        p->caret = (struct rect){ r.x + r.w - 1, y, 1, height };
        at += n;
        if (at == p->length)
            break;
        if (p->text[at] == ' ' || p->text[at] == '\n')
            at++;
    }

    struct rect c = p->caret, now = shown(p);   /* it has to be seen */
    look_at(w, limit(now.x, c.x + 1 - now.w, c.x),
            limit(now.y, c.y + c.h - now.h, c.y));
    caret_now();
    show_caret(w);
    paper_title(&p->paper);
}

static void type(struct window *w, const char *s, int n)
{
    struct paint *p = w->data;
    if (p->length + n > TEXT_MOST) {
        ask(CAUTION, "This is too much text. There can be about 4000 letters "
            "at one place.", "OK");
        return;
    }
    show_caret(w);
    for (int i = 0; i < n; i++) {
        char c = s[i] == '\t' ? ' ' : s[i];
        if ((unsigned char)c >= ' ' || c == '\n')
            p->text[p->length++] = c;
    }
    show_text(w);
}

static void rub_out(struct window *w)
{
    struct paint *p = w->data;
    show_caret(w);
    while (p->length > 0 && (p->text[--p->length] & 0xC0) == 0x80)
        ;
    show_text(w);
}

static void use_text(struct window *w, struct dot at)
{
    struct paint *p = w->data;
    let_go(w);
    p->writing = 1;
    p->text_x = at.x + 1;               /* the caret is where the click was */
    p->text_y = at.y - line_height(fonts[p->font]) / 2;
    show_text(w);
}

/* ---- pencil, brush, spray and eraser ------------------------------------ */

static struct pen pen_for(const struct paint *p, struct dot at)
{
    const struct bitmap *b = &p->canvas.dots;
    struct rect all = all_of(p);
    switch (p->tool) {
    case PENCIL:                /* white on black */
        return (struct pen){ 1, 0, inside(&all, at.x, at.y) &&
                                   dot(b, at.x, at.y) ? WHITE : BLACK };
    case ERASER:
        return (struct pen){ erasers[p->pen], 0, WHITE };
    default:
        return (struct pen){ pens[p->pen], 1, PATTERN + p->pattern };
    }
}

/* Some dots around this one. */
static void spray(int x, int y, int color)
{
    static unsigned random;
    for (int left = 8; left; ) {
        random = random * 1103515245 + 12345;
        int dx = (int)(random >> 16) % (2 * SPRAY_R + 1) - SPRAY_R;
        int dy = (int)(random >> 24) % (2 * SPRAY_R + 1) - SPRAY_R;
        if (dx * dx + dy * dy > SPRAY_R * SPRAY_R)
            continue;
        fill(x + dx, y + dy, 1, 1, color);
        left--;
    }
}

static void use_pen(struct window *w, int x, int y, int mods)
{
    struct paint *p = w->data;
    struct dot start = dot_at(p, x, y), from = start, to = start;
    struct pen pen = pen_for(p, start);
    int reach = p->tool == SPRAY ? SPRAY_R : pen.size, held = 1;
    int row = 0, column = 0;            /* stay in it: with Shift */
    for (;;) {
        struct rect r = between(from, to);
        int steps = p->tool == SPRAY ? max(r.w, r.h) / 4 + 1 : 0;
        touch(w, (struct rect){ r.x - reach, r.y - reach, r.w + 2 * reach,
                                r.h + 2 * reach });
        draw_shown(p);
        for (int i = 1; i <= steps; i++)
            spray(from.x + (to.x - from.x) * i / steps,
                  from.y + (to.y - from.y) * i / steps, pen.color);
        if (p->tool != SPRAY)
            draw_stroke(from.x, from.y, to.x, to.y, &pen);
        draw_into(0);
        if (!held)
            break;
        from = to;
        held = mouse_held(w, &x, &y);
        to = dot_at(p, x, y);
        if (mods & MOD_SHIFT && !row && !column) {
            int dx = max(to.x, start.x) - min(to.x, start.x);
            int dy = max(to.y, start.y) - min(to.y, start.y);
            row = dx > dy;
            column = dy > dx;
        }
        if (mods & MOD_SHIFT && !column)
            to.y = start.y;
        if (mods & MOD_SHIFT && !row)
            to.x = start.x;
    }
    end_step(w);
}

/* ---- lines and shapes --------------------------------------------------- */

/* The end of a line in one of eight directions. */
static struct dot straight(struct dot from, struct dot to)
{
    int dx = max(to.x, from.x) - min(to.x, from.x);
    int dy = max(to.y, from.y) - min(to.y, from.y);
    if (dx > 2 * dy)
        to.y = from.y;
    else if (dy > 2 * dx)
        to.x = from.x;
    else
        to = square(from, to);
    return to;
}

static void draw_shape(const struct paint *p, struct dot from, struct dot to)
{
    struct rect r = between(from, to);
    int pen = pens[p->pen];
    if (p->tool == LINE) {
        draw_line(from.x, from.y, to.x, to.y, pen);
        return;
    }
    if (r.w == 1 && r.h == 1)           /* it was only a click */
        return;
    if (p->tool == FULL_BOX)
        fill(r.x, r.y, r.w, r.h, PATTERN + p->pattern);
    if (p->tool == FULL_OVAL)
        fill_oval(r.x, r.y, r.w, r.h, PATTERN + p->pattern);
    if (p->tool == OVAL || p->tool == FULL_OVAL) {
        draw_oval(r.x, r.y, r.w, r.h, pen, BLACK);
        return;
    }
    draw_box(r.x, r.y, r.w, r.h, pen, BLACK);
}

/* It follows the mouse until the button is let go. */
static void use_shape(struct window *w, int x, int y, int mods)
{
    struct paint *p = w->data;
    struct dot from = dot_at(p, x, y), to = from;
    int reach = p->tool == LINE ? pens[p->pen] : 0;
    for (int held = 1;; ) {
        if (mods & MOD_SHIFT)
            to = p->tool == LINE ? straight(from, to) : square(from, to);
        struct rect r = between(from, to);
        drop_step(w);
        touch(w, (struct rect){ r.x - reach, r.y - reach, r.w + 2 * reach,
                                r.h + 2 * reach });
        draw_shown(p);
        draw_shape(p, from, to);
        draw_into(0);
        if (!held)
            break;
        held = mouse_held(w, &x, &y);
        to = dot_at(p, x, y);
    }
    end_step(w);
}

/* ---- the other tools ---------------------------------------------------- */

static void use_fill(struct window *w, struct dot at)
{
    struct paint *p = w->data;
    if (canvas_fill(&p->canvas, at.x, at.y, patterns[p->pattern]))
        show(w, p->canvas.changed);
    else
        no_room();
    end_step(w);
}

static void use_hand(struct window *w, int x, int y)
{
    struct paint *p = w->data;
    struct dot start = { p->x, p->y };
    int from_x = x, from_y = y, held = 1;
    while (held) {
        held = mouse_held(w, &x, &y);
        /* Half a dot is enough for the next one. */
        int half = (1 << p->zoom) / 2;
        look_at(w, start.x + ((from_x - x + half) >> p->zoom),
                start.y + ((from_y - y + half) >> p->zoom));
    }
}

static void choose_tool(struct window *w, enum tool tool)
{
    struct paint *p = w->data;
    /* Once more on Zoom, and everything is as it was before. */
    if (tool == MAGNIFY && p->zoom) {
        zoom_out(w);
        return;
    }
    /* With these, something can stay selected. */
    if (p->writing || (tool != SELECT && tool != HAND && tool != MAGNIFY))
        let_go(w);
    p->tool = tool;
    redraw_part(w, 0, 0, TOOLS_W, VIEW_H);
}

static void choose_pen(struct window *w, int i)
{
    struct paint *p = w->data;
    if (chosen_pen(p) < 0)
        return;
    if (p->tool != WRITE) {
        p->pen = i;
    } else {
        show_caret(w);
        p->font = i;
        if (p->writing)
            show_text(w);
    }
    redraw_part(w, 0, PENS_Y, TOOLS_W, VIEW_H - PENS_Y);
}

/* Where the tool can be used: on the picture, as far as it is shown. But Zoom
 * has to find also one that is a dot in the grey. */
static struct rect reach_of(const struct paint *p)
{
    struct rect all = all_of(p), r = in_window(p, &all);
    return p->tool == MAGNIFY ? view : common(&r, &view);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct paint *p = w->data;
    (void)clicks;
    for (int i = 0; i < TOOLS; i++) {
        struct rect r = tool_place(i);
        if (inside(&r, x, y))
            choose_tool(w, (enum tool)i);
    }
    for (int i = 0; i < pen_count(p); i++) {
        struct rect r = pen_place(p, i);
        if (inside(&r, x, y))
            choose_pen(w, i);
    }
    for (int i = 0; i < PATTERNS; i++) {
        struct rect r = pattern_place(i);
        if (inside(&r, x, y))
            p->pattern = i;
    }
    if (y >= PATTERN_Y)
        redraw_part(w, 0, PATTERN_Y, TOOLS_W, PATTERN_W);

    struct rect reach = reach_of(p);
    struct dot at = dot_at(p, x, y);
    if (!inside(&reach, x, y))
        return;
    switch (p->tool) {
    case SELECT:
        use_select(w, x, y, mods);
        break;
    case HAND:
        use_hand(w, x, y);
        break;
    case FILL:
        use_fill(w, at);
        break;
    case WRITE:
        use_text(w, at);
        break;
    case MAGNIFY:
        if (p->zoom)
            zoom_out(w);
        else
            set_zoom(w, ZOOM, at);
        break;
    case PENCIL:
    case BRUSH:
    case SPRAY:
    case ERASER:
        use_pen(w, x, y, mods);
        break;
    default:
        use_shape(w, x, y, mods);
    }
}

static int pointer(struct window *w, int x, int y)
{
    const struct paint *p = w->data;
    struct rect reach = reach_of(p);
    struct dot at = dot_at(p, x, y);
    if (!inside(&reach, x, y))
        return ARROW;
    switch (p->tool) {
    case SELECT:
        return inside(&p->selected, at.x, at.y) ? ARROW : CROSS;
    case HAND:
        return PALM;
    case WRITE:
        return BEAM;
    case ERASER:                /* as large as what it takes away */
        return p->zoom ? CROSS : SQUARE + p->pen;
    default:
        return CROSS;
    }
}

/* ---- keys and commands -------------------------------------------------- */

static void key(struct window *w, int key, const struct event *e)
{
    struct paint *p = w->data;
    int dx = (key == KEY_RIGHT) - (key == KEY_LEFT);
    int dy = (key == KEY_DOWN) - (key == KEY_UP);
    if (key == 27) {
        let_go(w);
    } else if (p->writing) {
        if (key == '\b')
            rub_out(w);
        else if (key == '\n' || (key >= ' ' && key < KEY_UP))
            type(w, e->key, (int)strlen(e->key));
    } else if (p->selected.w) {
        if (key == '\b' || key == KEY_DELETE)
            delete_selected(w);
        else if ((dx || dy) && lift(w, 0))
            hold_at(w, p->selected.x + dx, p->selected.y + dy);
    }
}

static int copy(struct window *w)
{
    struct paint *p = w->data;
    struct bitmap b;
    const struct rect *s = &p->selected;
    if (!new_bitmap(&b, s->w, s->h)) {
        ask(CAUTION, "There isn't enough memory for the clipboard.", "OK");
        return 0;
    }
    draw_into(&b);
    if (p->lifted.words)
        draw_bitmap(&p->lifted, 0, 0);
    else
        draw_bitmap(&p->canvas.dots, -s->x, -s->y);
    draw_into(0);
    clip_picture(&b);
    return 1;
}

/* In the middle of what is shown, ready to be moved. */
static void paste(struct window *w)
{
    struct paint *p = w->data;
    struct bitmap b;
    choose_tool(w, SELECT);
    if (!new_bitmap(&b, clipped.w, clipped.h)) {
        no_room();
        return;
    }
    draw_into(&b);
    draw_bitmap(&clipped, 0, 0);
    draw_into(0);
    p->lifted = b;
    p->selected = (struct rect){ 0, 0, b.w, b.h };
    struct dot middle = dot_at(p, VIEW_X + VIEW_W / 2, VIEW_H / 2);
    hold_at(w, middle.x - b.w / 2, middle.y - b.h / 2);
}

static int can(struct window *w, int command)
{
    const struct paint *p = w->data;
    int drawing = p->canvas.changed.w > 0;
    switch (command) {
    case DO_NEW:        return 1;
    case DO_SAVE:       return paper_can_save(&p->paper);
    case DO_SAVE_AS:    return 1;
    case DO_UNDO:       return drawing || p->canvas.undo;
    case DO_REDO:       return !drawing && p->canvas.redo;
    case DO_CUT:
    case DO_COPY:       return p->selected.w > 0;
    case DO_PASTE:      return p->writing ? clipboard_size > 0
                                          : clipped.words != 0;
    case DO_SELECT_ALL: return 1;
    }
    return 0;
}

static void command(struct window *w, int command)
{
    struct paint *p = w->data;
    if (command == DO_COPY) {
        copy(w);
        return;
    }
    if (command == DO_PASTE && p->writing) {
        type(w, clipboard, clipboard_size);
        return;
    }
    if (command == DO_CUT) {
        if (copy(w))
            delete_selected(w);
        return;
    }
    int drawing = p->canvas.changed.w > 0, last = p->canvas.last_id;
    let_go(w);
    switch (command) {
    case DO_NEW:
        open_paint();
        break;
    case DO_SAVE:
        paper_save(&p->paper);
        break;
    case DO_SAVE_AS:
        paper_save_as(&p->paper);
        break;
    case DO_UNDO:
        /* If something was moved or typed, but no dot is different now, that
         * was no step, and it is enough to let it go. */
        if (p->canvas.undo && (!drawing || p->canvas.last_id != last))
            show_step(w, canvas_undo(&p->canvas));
        paper_title(&p->paper);
        break;
    case DO_REDO:
        show_step(w, canvas_redo(&p->canvas));
        paper_title(&p->paper);
        break;
    case DO_PASTE:
        paste(w);
        break;
    case DO_SELECT_ALL:
        choose_tool(w, SELECT);
        p->selected = all_of(p);
        show(w, p->selected);
        break;
    }
}

static void tick(struct window *w)
{
    struct paint *p = w->data;
    if (w == active) {
        show_caret(w);
        p->marched = (p->marched + 2) % 8;
        if (p->selected.w)
            show(w, p->selected);
    }
    paper_tick(&p->paper);
}

/* ---- files, and the window ---------------------------------------------- */

static int is_changed(struct window *w)
{
    return canvas_changed(&((struct paint *)w->data)->canvas);
}

static int is_empty(struct window *w)
{
    const struct bitmap *b = &((struct paint *)w->data)->canvas.dots;
    for (int i = 0; i < b->h * WORDS(b->w); i++)
        if (b->words[i])
            return 0;
    return 1;
}

static void set_saved(struct window *w, int saved)
{
    struct canvas *c = &((struct paint *)w->data)->canvas;
    if (saved)
        canvas_saved(c);
    else
        c->saved = -1;
}

static int write_picture(struct window *w, int fd)
{
    return bmp_write(fd, &((struct paint *)w->data)->canvas.dots);
}

static const struct paper_kind paper_kind = {
    .what = "picture", .ending = ".bmp", .is_changed = is_changed,
    .is_empty = is_empty, .set_saved = set_saved, .write = write_picture,
};

static int may_close(struct window *w)
{
    let_go(w);
    return paper_may_close(w->data);
}

static void close_paint(struct window *w)
{
    struct paint *p = w->data;
    paper_closed(&p->paper);
    canvas_free(&p->canvas);
    free(p);
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key, .tick = tick,
    .may_close = may_close, .close = close_paint, .can = can,
    .command = command, .pointer = pointer, .print = print,
};

/* Read a file. Returns 0 if that didn't work, and has said why. */
static int load(struct bitmap *b, const char *path, unsigned size, int *exact)
{
    const char *problem = bmp_too_large;
    int fd;
    forget();
    if (size <= BMP_MOST) {
        if ((fd = open(path, O_RDONLY)) < 0) {
            problem = "can't be opened.";
        } else {
            problem = bmp_read(fd, b, exact);
            close(fd);
        }
    }
    if (problem)
        complain_about(name_of(path), problem);
    return !problem;
}

/* A window for a file, or for a new picture if path is empty. */
static void open_window_for(const char *path)
{
    static const char fresh[] = "New Picture";
    struct paint *p = malloc(sizeof(*p));
    struct bitmap b = { 0, 0, 0 };
    int ready = p != 0, exact = 1;
    if (p) {
        memset(p, 0, sizeof(*p));
        paper_init(&p->paper, &paper_kind, path, fresh);
        p->tool = PENCIL;
        p->pattern = 1;
    }
    if (ready && *path) {
        busy();
        ready = load(&b, path, p->paper.entry.size, &exact);
        if (!ready) {
            free(p);
            return;
        }
        /* What had colours is something new: saving mustn't lose them. */
        if (!exact)
            paper_init(&p->paper, &paper_kind, "", fresh);
    } else if (ready) {
        new_bitmap(&b, VIEW_W, VIEW_H);
    }
    if (!ready || !canvas_init(&p->canvas, &b)) {
        ask(CAUTION, "There isn't enough memory for another picture.", "OK");
        free(p);
        return;
    }
    p->x = begin_at(0, b.w, VIEW_W);
    p->y = begin_at(0, b.h, VIEW_H);
    struct window *w = open_window(&kind, p->paper.name, WIDTH, HEIGHT, p);
    if (!w) {
        canvas_free(&p->canvas);
        free(p);
        return;
    }
    w->new_item = fresh;
    paper_opened(&p->paper, w);
}

void open_paint(void)
{
    open_window_for("");
}

void open_picture(const char *path)
{
    if (!paper_is_open(&paper_kind, path))
        open_window_for(path);
}
