#include "desktop.h"

/* The windows, and the loop in which everything happens. */

#define TITLE_HEIGHT 19
#define BAR          16         /* a scroll bar's width, with its left line */
#define TICK         50         /* from one call of tick to the next */

struct window *windows, *active;
int window_count;
struct machine machine;

static int mouse_x = SCREEN_W / 2, mouse_y = SCREEN_H / 2, mouse_down;
int mouse_mods;
static unsigned next_tick;
static int ticking;             /* a function for tick, console or run is
                                 * called */
static int caret_is_new;        /* it stays for one tick more */

/* What is pressed now. */
static struct {
    struct window *w;
    struct rect r;
    int radius, in_header;
} pressed;
static struct window *closing;          /* its close box is */

static struct rect outlines[32];
static int outline_count;

static const struct rect screen = { 0, 0, SCREEN_W, SCREEN_H };

/* ---- where things are --------------------------------------------------- */

static int has(const struct window *w, int flag)
{
    return w->kind->flags & flag;
}

/* The part that it draws in. */
static struct rect inner(const struct window *w)
{
    return (struct rect){ w->x, w->y, w->w, w->h };
}

/* With everything around it, but without the shadow. */
static struct rect outer(const struct window *w)
{
    struct rect r = inner(w);
    if (has(w, GROUND))
        return r;
    if (has(w, DIALOG))
        return (struct rect){ r.x - 4, r.y - 4, r.w + 8, r.h + 8 };
    int above = TITLE_HEIGHT + w->kind->header;
    r = (struct rect){ r.x - 1, r.y - above, r.w + 2, r.h + above + 1 };
    if (has(w, SCROLLS))
        r.w += BAR;
    if (has(w, SIDEWAYS))
        r.h += BAR;
    return r;
}

/* The part that doesn't scroll. */
static struct rect header(const struct window *w)
{
    return (struct rect){ w->x, w->y - w->kind->header, outer(w).w - 2,
                          w->kind->header };
}

static struct rect close_box(const struct window *w)
{
    struct rect r = outer(w);
    return (struct rect){ r.x + 9, r.y + 4, 11, 11 };
}

static struct rect size_box(const struct window *w)
{
    struct rect r = outer(w);
    return (struct rect){ r.x + r.w - BAR - 1, r.y + r.h - BAR - 1, BAR + 1,
                          BAR + 1 };
}

/* The scroll bar at the right, or the one below, with the lines around it. The
 * box for the size is at the end of one of them. */
static struct rect scroll_bar(const struct window *w, int sideways)
{
    int h = w->h + 2 - (has(w, RESIZES) && !has(w, SIDEWAYS) ? BAR : 0);
    return sideways ? (struct rect){ w->x - 1, w->y + w->h, w->w + 2, BAR + 1 }
                    : (struct rect){ w->x + w->w, w->y - 1, BAR + 1, h };
}

/* So much of what there is can't be seen: 0 or less if all can. */
static int hidden_of(const struct window *w, int sideways)
{
    return sideways ? w->wide - w->w : w->total - w->h;
}

/* How far the thumb can go. */
static int way_of(const struct window *w, int sideways)
{
    struct rect r = scroll_bar(w, sideways);
    return max((sideways ? r.w : r.h) - 3 * BAR - 1, 1);
}

static struct rect thumb(const struct window *w, int sideways)
{
    struct rect r = scroll_bar(w, sideways);
    int way = way_of(w, sideways), hidden = hidden_of(w, sideways);
    int at = min(sideways ? w->across : w->scroll, hidden); /* see stop */
    for (; hidden > 1000000; hidden /= 2)       /* way * at has to fit */
        at /= 2;
    at = BAR + (hidden > 0 ? way * at / hidden : 0);
    return (struct rect){ r.x + (sideways ? at : 0), r.y + (sideways ? 0 : at),
                          BAR + 1, BAR + 1 };
}

struct window *window_at(int x, int y)
{
    for (struct window *w = windows; w; w = w->below) {
        struct rect r = outer(w);
        if (inside(&r, x, y))
            return w;
    }
    return 0;
}

/* ---- drawing ------------------------------------------------------------ */

/* What has to be drawn again before the next event. */
#define DIRTY 8
static struct rect dirty[DIRTY];
static int dirty_count;

void redraw_screen(int x, int y, int w, int h)
{
    struct rect r = { x, y, w, h };
    r = common(&r, &screen);
    if (r.w <= 0 || r.h <= 0)
        return;
    /* One rectangle around those that touch, and for the last place in the
     * list around anything. */
    int i = 0;
    while (i < dirty_count && i < DIRTY - 1 && !overlap(&dirty[i], &r))
        i++;
    if (i < dirty_count) {
        struct rect *d = &dirty[i];
        int right = max(d->x + d->w, r.x + r.w);
        int bottom = max(d->y + d->h, r.y + r.h);
        r.x = min(d->x, r.x);
        r.y = min(d->y, r.y);
        r.w = right - r.x;
        r.h = bottom - r.y;
    } else {
        dirty_count++;
    }
    dirty[i] = r;
}

/* With its frame and shadow. */
static void redraw_all_of(const struct window *w)
{
    struct rect r = outer(w);
    redraw_screen(r.x, r.y, r.w + 1, r.h + 1);
}

void redraw(struct window *w)
{
    struct rect r = header(w);
    redraw_screen(w->x, w->y, w->w, w->h);
    redraw_screen(r.x, r.y, r.w, r.h);
}

void redraw_header(struct window *w, const struct rect *r)
{
    struct rect all = header(w), part = { all.x + r->x, all.y + r->y, r->w,
                                          r->h };
    part = common(&part, &all);
    redraw_screen(part.x, part.y, part.w, part.h);
}

void redraw_part(struct window *w, int x, int y, int width, int height)
{
    struct rect r = { w->x + x - w->across, w->y + y - w->scroll, width,
                      height };
    struct rect in = inner(w);
    r = common(&r, &in);
    redraw_screen(r.x, r.y, r.w, r.h);
}

static void draw_title(const struct window *w, const struct rect *r)
{
    int width = text_width(SYSTEM, w->title), most = r->w - 56;
    fill(r->x, r->y, r->w, TITLE_HEIGHT, WHITE);
    frame(r->x, r->y, r->w, TITLE_HEIGHT);
    if (width > most)
        width = most;
    int x = r->x + (r->w - width) / 2;
    if (w == active) {
        struct rect box = close_box(w);
        for (int y = 4; y < 16; y += 2)
            fill(r->x + 2, r->y + y, r->w - 4, 1, BLACK);
        fill(box.x - 1, box.y, box.w + 2, box.h, WHITE);
        frame(box.x, box.y, box.w, box.h);
        if (w == closing)
            fill(box.x + 3, box.y + 3, box.w - 6, box.h - 6, BLACK);
        fill(x - 7, r->y + 1, width + 13, TITLE_HEIGHT - 2, WHITE);
    }
    draw_text_in(SYSTEM, x, r->y + 2, width, w->title, BLACK, CENTER);
}

/* For the ends of a scroll bar. */
void draw_arrow(int x, int y, int down, int sideways)
{
    for (int i = 0; i < 5; i++) {
        int at = down ? 10 - i : 6 + i;
        if (sideways)
            fill(x + at, y + 8 - i, 1, 2 * i + 1, BLACK);
        else
            fill(x + 8 - i, y + at, 2 * i + 1, 1, BLACK);
    }
}

static void draw_scroll_bar(const struct window *w, int sideways)
{
    struct rect r = scroll_bar(w, sideways), t = thumb(w, sideways);
    /* The box at its other end. */
    int x = r.x + (sideways ? r.w - BAR - 1 : 0);
    int y = r.y + (sideways ? 0 : r.h - BAR - 1);
    frame(r.x, r.y, r.w, r.h);
    frame(r.x, r.y, BAR + 1, BAR + 1);
    frame(x, y, BAR + 1, BAR + 1);
    draw_arrow(r.x, r.y, 0, sideways);
    draw_arrow(x, y, 1, sideways);
    if (hidden_of(w, sideways) > 0) {
        int end = sideways ? 0 : BAR, side = sideways ? BAR : 0;
        fill(r.x + side + 1, r.y + end + 1, r.w - 2 * side - 2,
             r.h - 2 * end - 2, LIGHT_GREY);
        fill(t.x, t.y, t.w, t.h, WHITE);
        frame(t.x, t.y, t.w, t.h);
    }
}

/* Around the part that the window draws. There is nothing in them if it isn't
 * active. */
static void draw_scroll_bars(const struct window *w)
{
    fill(w->x + w->w, w->y - 1, 1, w->h + 2, BLACK);
    if (has(w, SIDEWAYS))
        fill(w->x, w->y + w->h, w->w, 1, BLACK);
    if (w != active)
        return;
    draw_scroll_bar(w, 0);
    if (has(w, SIDEWAYS))
        draw_scroll_bar(w, 1);
    if (has(w, RESIZES)) {
        struct rect s = size_box(w);
        for (int i = 3; i < BAR - 2; i += 3)
            draw_line(s.x + i, s.y + BAR - 3, s.x + BAR - 3, s.y + i, 1);
    }
}

/* The outline and all around the part that the window draws itself. */
static void draw_frame(const struct window *w)
{
    struct rect r = outer(w);
    if (has(w, DIALOG)) {
        fill(r.x, r.y, r.w, r.h, WHITE);
        frame(r.x, r.y, r.w, r.h);
        frame(r.x + 2, r.y + 2, r.w - 4, r.h - 4);
        frame(r.x + 3, r.y + 3, r.w - 6, r.h - 6);
        return;
    }
    fill(r.x + r.w, r.y + 1, 1, r.h, BLACK);            /* the shadow */
    fill(r.x + 1, r.y + r.h, r.w, 1, BLACK);
    fill(r.x, r.y, r.w, r.h, WHITE);
    draw_title(w, &r);
    if (has(w, SCROLLS))
        draw_scroll_bars(w);
    frame(r.x, r.y, r.w, r.h);
}

static void draw_pressed(const struct window *w, int in_header)
{
    const struct rect *r = &pressed.r;
    if (pressed.w == w && pressed.in_header == in_header)
        fill_round(r->x, r->y, r->w, r->h, pressed.radius, INVERTED);
}

/* What is in r of a window. */
static void draw_window(struct window *w, const struct rect *r)
{
    struct rect around = outer(w), in = inner(w), clip;
    around.w++;
    around.h++;
    if (!overlap(&around, r))
        return;
    if (!has(w, GROUND)) {
        draw_on(0, 0, r);
        draw_frame(w);
    }
    if (w->kind->draw_header) {
        struct rect top = header(w);
        clip = common(&top, r);
        draw_on(top.x, top.y, &clip);
        w->kind->draw_header(w, top.w);
        draw_pressed(w, 1);
    }
    clip = common(&in, r);
    if (clip.w > 0 && clip.h > 0) {
        draw_on(w->x - w->across, w->y - w->scroll, &clip);
        w->kind->draw(w);
        draw_pressed(w, 0);
    }
}

/* Dragging leaves the picture under the outline as it is: its dots are turned
 * round. On the grey ground that would only be grey again, so there it is every
 * other one, which makes the outline black. */
static void draw_outlines(void)
{
    int color = background == GREY_BACKGROUND ? GREY_INVERTED : INVERTED;
    for (int i = 0; i < outline_count; i++) {
        const struct rect *r = &outlines[i];
        fill(r->x, r->y, r->w, 1, color);
        fill(r->x, r->y + r->h - 1, r->w, 1, color);
        fill(r->x, r->y + 1, 1, r->h - 2, color);
        fill(r->x + r->w - 1, r->y + 1, 1, r->h - 2, color);
    }
}

static void draw_corners(void)
{
    /* How much of the first rows is black. */
    static const unsigned char inset[] = { 5, 3, 2, 1, 1 };
    for (int i = 0; i < 5; i++) {
        int n = inset[i], right = SCREEN_W - n, y = SCREEN_H - 1 - i;
        fill(0, i, n, 1, BLACK);
        fill(right, i, n, 1, BLACK);
        fill(0, y, n, 1, BLACK);
        fill(right, y, n, 1, BLACK);
    }
}

/* Draw again what has changed, and show it. */
void refresh(void)
{
    for (int i = 0; i < dirty_count; i++) {
        const struct rect *r = &dirty[i];
        /* Nothing has to be drawn below a window that covers all of it. */
        struct window *w = windows;
        while (w->below) {
            struct rect o = outer(w);
            if (r->x >= o.x && r->x + r->w <= o.x + o.w &&
                r->y >= o.y && r->y + r->h <= o.y + o.h)
                break;
            w = w->below;
        }
        /* From there up to the top one. The list only leads down, and there
         * can be too many windows for a function that calls itself. */
        for (;;) {
            struct window *above = windows;
            draw_window(w, r);
            if (w == windows)
                break;
            while (above->below != w)
                above = above->below;
            w = above;
        }
        draw_on(0, 0, r);
        draw_menus();
        draw_corners();
        draw_outlines();
        screen_show(screen_bits, r->y, r->y + r->h);
    }
    dirty_count = 0;
}

void show_outlines(const struct rect *r, int n)
{
    int top = SCREEN_H, bottom = 0;
    refresh();
    draw_on(0, 0, &screen);
    /* Drawing the old ones once more takes them away. */
    for (int turn = 0; turn < 2; turn++) {
        draw_outlines();
        for (int i = 0; i < outline_count; i++) {
            top = min(top, outlines[i].y);
            bottom = max(bottom, outlines[i].y + outlines[i].h);
        }
        if (turn == 0) {
            outline_count = min(n, sizeof(outlines) / sizeof(outlines[0]));
            memcpy(outlines, r, (size_t)outline_count * sizeof(*r));
        }
    }
    top = max(top, 0);
    bottom = min(bottom, SCREEN_H);
    if (top < bottom)
        screen_show(screen_bits, top, bottom);
}

/* ---- opening and closing ------------------------------------------------ */

/* For a dialog, which may have to say that there is no more memory. Only if
 * that happens in another dialog, both need one. */
static struct window for_dialog;
struct rect keep_in_sight;

/* A title bar must not get out of reach. */
static void place_window(struct window *w, int x, int y)
{
    w->x = limit(x, 40 - w->w, SCREEN_W - 40);
    w->y = limit(y, MENU_HEIGHT + TITLE_HEIGHT + w->kind->header,
                 SCREEN_H + w->kind->header - 8);
}

/* A new window goes to the first of these places, each a little further down
 * than the one before, where no other begins. So one that is closed and
 * opened again is where it was. */
static void find_place(struct window *new)
{
    int w = new->w, most = SCREEN_W - 70 - w;
    int lowest = SCREEN_H - 8 - new->h - new->kind->header -
                 (has(new, SIDEWAYS) ? BAR : 0);
    if (most < 1) {             /* it covers the icons: as little as it can */
        place_window(new, (SCREEN_W - w) / 2,
                     MENU_HEIGHT + TITLE_HEIGHT + 4 + new->kind->header);
        return;
    }
    for (int i = 0; i < 30; i++) {
        const struct window *other = windows;
        int x = limit(24 + i % 6 * 18, 1, most), near = 9;
        int y = limit(50 + i % 5 * 20, 0, lowest);
        /* One as large as that of Paint has no room for such steps. But the
         * upper edge of the first four can be seen, to click there, and no
         * two are at the same place. */
        if (most < 32 && lowest < 70) {
            x = 3 + (i + i / 5 + 1) % 5 * 4;
            y = 42 + (i + 1) % 5 * 4;
            near = 0;
        }
        place_window(new, x, y + new->kind->header);
        struct rect r = outer(new);
        r = (struct rect){ r.x - near, r.y - near, 2 * near + 1,
                           2 * near + 1 };
        while (other && !inside(&r, outer(other).x, outer(other).y))
            other = other->below;
        if (!other)
            break;
    }
}

struct window *open_window(const struct window_kind *kind, const char *title,
                           int w, int h, void *data)
{
    struct window *new = &for_dialog;
    if (!(kind->flags & DIALOG) || for_dialog.kind)
        new = malloc(sizeof(*new));
    if (!new) {
        if (!(kind->flags & DIALOG))
            complain("There isn't enough memory for another window.");
        return 0;
    }
    memset(new, 0, sizeof(*new));
    new->kind = kind;
    new->data = data;
    new->w = new->wide = w;
    new->h = new->total = h;
    snprintf(new->title, sizeof(new->title), "%s", title);
    if (kind->flags & GROUND) {
        new->y = SCREEN_H - h;
    } else if (kind->flags & DIALOG) {
        const struct rect *r = &keep_in_sight;
        new->x = (SCREEN_W - w) / 2;
        new->y = MENU_HEIGHT + (SCREEN_H - MENU_HEIGHT - h) / 3;
        if (r->h)
            new->y = limit(r->y < SCREEN_H / 2 ? r->y + r->h + 16
                                               : r->y - 16 - h,
                           MENU_HEIGHT + 8, SCREEN_H - 8 - h);
    } else {
        find_place(new);
    }
    if (!(kind->flags & (GROUND | DIALOG)))
        new->place = ++window_count;
    new->below = windows;
    windows = new;
    if (active)
        redraw_all_of(active);
    active = new;
    redraw_all_of(new);
    menus_follow();
    return new;
}

static void take_out(struct window *w)
{
    struct window **p = &windows;
    while (*p != w)
        p = &(*p)->below;
    *p = w->below;
}

void activate(struct window *w)
{
    if (w == active)
        return;
    redraw_all_of(active);
    if (!has(w, GROUND)) {
        take_out(w);
        w->below = windows;
        windows = w;
    }
    active = w;
    redraw_all_of(w);
    menus_follow();
}

int raise_window(const struct window_kind *kind)
{
    struct window *w = windows;
    while (w && w->kind != kind)
        w = w->below;
    if (w)
        activate(w);
    return w != 0;
}

struct window *window_in_menu(int place)
{
    struct window *w = windows;
    while (w && w->place != place)
        w = w->below;
    return w;
}

/* The one in front goes behind all others. So going on like this shows one
 * after the other. */
void next_window(void)
{
    struct window *front = windows, *last = front;
    while (last->below->below)          /* the ground stays below it */
        last = last->below;
    activate(front->below);
    take_out(front);
    front->below = last->below;
    last->below = front;
}

static int may_close(struct window *w)
{
    return !w->kind->may_close || w->kind->may_close(w);
}

static void remove_window(struct window *w)
{
    if (w->kind->close)
        w->kind->close(w);
    redraw_all_of(w);
    take_out(w);
    if (active == w)
        active = windows;
    redraw_all_of(active);
    menus_follow();
    if (w->place) {
        window_count--;
        for (struct window *other = windows; other; other = other->below)
            if (other->place > w->place)
                other->place--;
    }
    if (w == &for_dialog)
        w->kind = 0;
    else
        free(w);
}

int close_window(struct window *w)
{
    /* From tick at any moment, but not while somebody works with it. The
     * command of a menu would go to another one. */
    if (ticking && (mouse_down || menu_is_open || has(windows, DIALOG)))
        return 0;
    if (has(w, GROUND) || !may_close(w))
        return 0;
    remove_window(w);
    return 1;
}

/* All questions come before the first window goes: after a Cancel, nothing is
 * lost. */
int close_all(void)
{
    for (struct window *w = windows, *next; w; w = next) {
        next = w->below;                /* asking brings it to the front */
        if (!may_close(w))
            return 0;
    }
    while (windows->below)
        remove_window(windows);
    return 1;
}

void set_title(struct window *w, const char *title)
{
    redraw_menu();              /* before and after: its width may change */
    snprintf(w->title, sizeof(w->title), "%s", title);
    redraw_menu();
    redraw_all_of(w);
}

void set_size(struct window *w, int width, int height)
{
    int above = MENU_HEIGHT + TITLE_HEIGHT + w->kind->header;
    redraw_all_of(w);
    w->w = w->wide = width;
    w->h = w->total = height;
    place_window(w, limit(w->x, 1, SCREEN_W - 2 - width),
                 limit(w->y, above, SCREEN_H - 2 - height));
    redraw_all_of(w);
}

/* ---- scrolling ---------------------------------------------------------- */

void scroll_to(struct window *w, int y)
{
    y = limit(y, 0, w->total - w->h);
    if (has(w, BY_LINES))
        y -= y % w->kind->line;
    if (y != w->scroll) {
        w->scroll = y;
        redraw_all_of(w);
    }
}

void set_total(struct window *w, int total)
{
    if (total != w->total) {
        w->total = total;
        redraw_all_of(w);
    }
    scroll_to(w, w->scroll);
}

void scroll_sideways(struct window *w, int x)
{
    int (*stop)(struct window *, int, int) = w->kind->stop;
    int most = max(w->wide - w->w, 0);
    x = limit(x, 0, most);
    if (stop)                           /* at the end, all can be seen */
        x = stop(w, x, x == most ? 1 : -1);
    if (x != w->across) {
        w->across = x;
        redraw_all_of(w);
    }
}

void set_wide(struct window *w, int wide)
{
    if (wide != w->wide) {
        w->wide = wide;
        redraw_all_of(w);
    }
    scroll_sideways(w, w->across);
}

void scroll_into_view(struct window *w, int y, int height)
{
    if (y < w->scroll)
        scroll_to(w, y);
    else if (y + height > w->scroll + w->h)
        scroll_to(w, y + height - w->h);
}

static void drag_thumb(struct window *w, int from, int sideways)
{
    int way = way_of(w, sideways), hidden = hidden_of(w, sideways);
    int start = sideways ? w->across : w->scroll;
    struct event e;
    while (mouse_down) {
        wait_event(&e, FOREVER);
        /* by * hidden may be too much */
        int by = (sideways ? mouse_x : mouse_y) - from;
        by = start + by * (hidden / way) + by * (hidden % way) / way;
        if (sideways)
            scroll_sideways(w, by);
        else
            scroll_to(w, by);
    }
}

/* One step or a page. Sideways, it is at least to the next place where the
 * window wants to stop. */
static void scroll_on(struct window *w, int sideways, int back, int page)
{
    int line = w->kind->line, by = !page ? line : sideways ? w->w * 3 / 4
                                                           : w->h - line;
    int x = w->across + (back ? -by : by), way = back ? -1 : 1;
    if (!sideways) {
        scroll_to(w, w->scroll + (back ? -by : by));
        return;
    }
    if (w->kind->stop) {
        int next = w->kind->stop(w, w->across + way, way);
        x = !page ? next : back ? min(x, next) : max(x, next);
    }
    scroll_sideways(w, x);
}

/* An arrow goes on for as long as it is held, and the track until the thumb
 * is there. */
static void use_scroll_bar(struct window *w, int x, int y, int sideways)
{
    struct rect r = scroll_bar(w, sideways), t = thumb(w, sideways);
    int from = sideways ? x - r.x : y - r.y, end = sideways ? r.w : r.h;
    int arrow = from < BAR || from >= end - BAR;
    int back = sideways ? x < t.x : y < t.y;
    struct event e;
    if (hidden_of(w, sideways) <= 0)
        return;
    if (inside(&t, x, y)) {
        drag_thumb(w, sideways ? x : y, sideways);
        return;
    }
    for (unsigned pause = 30; mouse_down; pause = 5) {
        t = thumb(w, sideways);
        int before = sideways ? mouse_x < t.x : mouse_y < t.y;
        int behind = sideways ? mouse_x >= t.x + t.w : mouse_y >= t.y + t.h;
        if (inside(&r, mouse_x, mouse_y) &&
            (arrow || (back ? before : behind)))
            scroll_on(w, sideways, back, !arrow);
        unsigned until = ticks() + pause;
        while (mouse_down && (int)(until - ticks()) > 0)
            wait_event(&e, until - ticks());
    }
}

/* ---- moving a window and changing its size ------------------------------ */

/* An outline follows the mouse, and the window itself only when the button is
 * let go. */
static void drag_window(struct window *w, int x, int y)
{
    struct rect r = outer(w), start = r;
    struct event e;
    int moved = 0;
    while (mouse_down) {
        wait_event(&e, FOREVER);
        if (mouse_x != x || mouse_y != y)
            moved = 1;
        if (moved) {
            r.x = start.x + mouse_x - x;
            r.y = max(start.y + mouse_y - y, MENU_HEIGHT);
            show_outlines(&r, 1);
        }
    }
    show_outlines(0, 0);
    if (moved) {
        redraw_all_of(w);
        place_window(w, w->x + r.x - start.x, w->y + r.y - start.y);
        redraw_all_of(w);
    }
}

static void resize_window(struct window *w, int x, int y)
{
    struct rect r = outer(w);
    struct event e;
    int width = w->w, height = w->h;
    /* Its title must stay in reach, as in place_window. */
    int least = max(w->kind->min_w, 40 - w->x);
    while (mouse_down) {
        wait_event(&e, FOREVER);
        width = limit(w->w + mouse_x - x, least, SCREEN_W - 2 - BAR);
        height = limit(w->h + mouse_y - y, w->kind->min_h,
                       SCREEN_H - w->y - 2 -
                       (has(w, SIDEWAYS) ? BAR : 0));
        struct rect new = { r.x, r.y, r.w + width - w->w,
                            r.h + height - w->h };
        show_outlines(&new, 1);
    }
    show_outlines(0, 0);
    if (width == w->w && height == w->h)
        return;
    redraw_all_of(w);
    w->w = width;
    w->h = height;
    if (w->kind->resized)
        w->kind->resized(w);
    redraw_all_of(w);
    scroll_to(w, w->scroll);
    scroll_sideways(w, w->across);
}

/* ---- the mouse ---------------------------------------------------------- */

int mouse_in(const struct window *w, int *x, int *y)
{
    *x = mouse_x - w->x + w->across;
    *y = mouse_y - w->y + w->scroll;
    return mouse_down;
}

int mouse_held(struct window *w, int *x, int *y)
{
    struct event e;
    if (mouse_down)
        wait_event(&e, 5);
    return mouse_in(w, x, y);
}

static void redraw_pressed(void)
{
    const struct rect *r = &pressed.r;
    if (pressed.w && pressed.in_header)
        redraw_header(pressed.w, r);
    else if (pressed.w)
        redraw_part(pressed.w, r->x, r->y, r->w, r->h);
}

static void show_pressed(struct window *w, const struct rect *r, int radius,
                         int in_header)
{
    redraw_pressed();
    pressed.w = w;
    if (w) {
        pressed.r = *r;
        pressed.radius = radius;
        pressed.in_header = in_header;
        redraw_pressed();
    }
}

static int press_until(struct window *w, const struct rect *r, int radius,
                       int in_header)
{
    struct event e;
    int on, shown = 0;
    for (;;) {
        int left = in_header ? w->x : w->x - w->across;
        int top = in_header ? header(w).y : w->y - w->scroll;
        on = inside(r, mouse_x - left, mouse_y - top);
        if (on != shown)
            show_pressed(on ? w : 0, r, radius, in_header);
        shown = on;
        if (!mouse_down)
            break;
        wait_event(&e, FOREVER);
    }
    show_pressed(0, 0, 0, 0);
    return on;
}

int press(struct window *w, const struct rect *r, int radius)
{
    return press_until(w, r, radius, 0);
}

int press_header(struct window *w, const struct rect *r)
{
    return press_until(w, r, 0, 1);
}

void flash(struct window *w, const struct rect *r, int radius)
{
    show_pressed(w, r, radius, 0);
    hold_on(6);
    show_pressed(0, 0, 0, 0);
}

static void use_close_box(struct window *w)
{
    struct rect r = close_box(w);
    struct event e;
    do {
        struct window *now = inside(&r, mouse_x, mouse_y) ? w : 0;
        if (now != closing) {
            closing = now;
            redraw_screen(r.x, r.y, r.w, r.h);
        }
        wait_event(&e, FOREVER);
    } while (mouse_down);
    closing = 0;
    redraw_screen(r.x, r.y, r.w, r.h);
    if (inside(&r, mouse_x, mouse_y))
        close_window(w);
}

/* The pointer for the place where the mouse is. */
static void show_pointer(int which)
{
    static int shown = -1;
    struct pointer p;
    if (which == shown)
        return;
    shown = which;
    memset(&p, 0, sizeof(p));
    for (int i = 0; i < art[which].h; i++) {
        p.bits[i] = (unsigned short)(art[which].bits[i] >> 16);
        p.mask[i] = (unsigned short)(art[which].mask[i] >> 16);
    }
    /* All others mean the dot in their middle. */
    p.hot_x = which == ARROW ? 1 : which == FINGER ? 5 : art[which].w / 2;
    p.hot_y = which == ARROW || which == FINGER ? 1 : art[which].h / 2;
    set_pointer(&p);
}

static int pointer_here(void)
{
    struct window *w = window_at(mouse_x, mouse_y);
    if (has(active, WAITS) && w != active)
        return WAIT;
    if (menu_is_open || w != active)
        return ARROW;
    struct rect r = inner(w), top = header(w);
    if (w->kind->pointer_header && inside(&top, mouse_x, mouse_y))
        return w->kind->pointer_header(w, mouse_x - top.x, mouse_y - top.y);
    if (!w->kind->pointer || !inside(&r, mouse_x, mouse_y))
        return ARROW;
    return w->kind->pointer(w, mouse_x - w->x + w->across,
                            mouse_y - w->y + w->scroll);
}

void busy(void)
{
    refresh();
    show_pointer(WAIT);
}

static void click(struct window *w, const struct event *e, int clicks)
{
    struct rect in = inner(w), r = outer(w);
    int title = !has(w, GROUND) && e->y < r.y + TITLE_HEIGHT;
    if (w != active) {
        /* It only comes to the front, but it can be dragged at once. There
         * was no close box to be seen yet. */
        activate(w);
        if (title)
            drag_window(w, e->x, e->y);
        if (!has(w, GROUND))
            return;
    }
    struct rect close = close_box(w), size = size_box(w), top = header(w);
    struct rect bar = scroll_bar(w, 0), below = scroll_bar(w, 1);
    if (inside(&in, e->x, e->y)) {
        if (w->kind->click)
            w->kind->click(w, e->x - w->x + w->across,
                           e->y - w->y + w->scroll, clicks, e->mods);
    } else if (has(w, DIALOG)) {
        return;
    } else if (inside(&close, e->x, e->y)) {
        use_close_box(w);
    } else if (title) {
        drag_window(w, e->x, e->y);
    } else if (w->kind->click_header && inside(&top, e->x, e->y)) {
        w->kind->click_header(w, e->x - top.x, e->y - top.y, clicks, e->mods);
    } else if (has(w, SCROLLS) && inside(&bar, e->x, e->y)) {
        use_scroll_bar(w, e->x, e->y, 0);
    } else if (has(w, SIDEWAYS) && inside(&below, e->x, e->y)) {
        use_scroll_bar(w, e->x, e->y, 1);
    } else if (has(w, RESIZES) && inside(&size, e->x, e->y)) {
        resize_window(w, e->x, e->y);
    }
}

/* ---- the loop ----------------------------------------------------------- */

int key_of(const struct event *e)
{
    static const struct {
        char text[6];
        int key;
    } special[] = {
        { "\x1b[A", KEY_UP }, { "\x1b[B", KEY_DOWN }, { "\x1b[C", KEY_RIGHT },
        { "\x1b[D", KEY_LEFT }, { "\x1b[H", KEY_HOME }, { "\x1b[F", KEY_END },
        { "\x1b[3~", KEY_DELETE }, { "\x1b[5~", KEY_PAGE_UP },
        { "\x1b[6~", KEY_PAGE_DOWN },
    };
    uint32_t c;
    for (unsigned i = 0; i < sizeof(special) / sizeof(special[0]); i++)
        if (strcmp(special[i].text, e->key) == 0)
            return special[i].key;
    return utf8_get(e->key, sizeof(e->key), &c) ? (int)c : 0;
}

static void press_key(const struct event *e)
{
    int key = key_of(e);
    if ((e->mods & MOD_CTRL) && key < ' ' && !has(active, ALL_KEYS) &&
        !has(active, DIALOG)) {
        menu_key(key + 'A' - 1);
    } else if (key && active->kind->key) {
        active->kind->key(active, key, e);
    }
}

/* What has to be done twice in a second. */
static void tick(void)
{
    struct machine now;
    if (machine_info(&now) == 0) {
        int same = now.minute == machine.minute && now.hour == machine.hour;
        machine = now;
        if (!same)
            redraw_time();
    }
    if (!caret_is_new)
        caret = !caret;
    caret_is_new = 0;
    ticking = 1;
    for (struct window *w = windows, *next; w; w = next) {
        next = w->below;                /* it may close itself */
        if (w->kind->tick)
            w->kind->tick(w);
    }
    ticking = 0;
}

void caret_now(void)
{
    caret = caret_is_new = 1;
}

/* Each window that has something to do gets its turn. Returns in how many
 * ticks the first of them wants the next one. */
static unsigned run_windows(void)
{
    unsigned soonest = FOREVER;
    ticking = 1;
    for (struct window *w = windows; w; w = w->below) {
        unsigned next = w->kind->run ? w->kind->run(w) : FOREVER;
        soonest = next < soonest ? next : soonest;
    }
    ticking = 0;
    return soonest;
}

void hold_on(unsigned n)
{
    unsigned until = ticks() + n, pause;
    int left;
    do {
        pause = run_windows();
        refresh();
        left = (int)(until - ticks());
        if (left > 0 && pause)
            sleep(pause < (unsigned)left ? pause : (unsigned)left);
    } while (left > 0);
}

/* So that the shell doesn't switch off without a word. */
static void tell_unsaved(void)
{
    static int told;
    int now = papers_changed() || programs_run();
    if (now != told)
        unsaved(now);
    told = now;
}

int wait_event(struct event *e, unsigned n)
{
    unsigned start = ticks();
    for (;;) {
        int left = (int)(next_tick - ticks());
        if (left <= 0 || left > TICK) {     /* next_tick begins with 0 */
            next_tick = ticks() + (left = TICK);
            tick();
        }
        /* The turns are short, so nobody notices them. */
        unsigned pause = run_windows(), gone = ticks() - start;
        refresh();
        show_pointer(pointer_here());
        tell_unsaved();

        if (n != FOREVER && gone > n)
            gone = n;
        if (n != FOREVER && n - gone < (unsigned)left)
            left = (int)(n - gone);
        if (pause < (unsigned)left)
            left = (int)pause;
        int got = next_event(e, (unsigned)left);
        if (got < 0)
            exit(1);
        if (!got && n != FOREVER && ticks() - start >= n)
            return 0;
        if (!got)
            continue;

        if (e->type == EV_CONSOLE) {
            ticking = 1;
            for (struct window *w = windows, *next; w; w = next) {
                next = w->below;
                if (w->kind->console)
                    w->kind->console(w);
            }
            ticking = 0;
            /* A program that prints without end has the next one ready at
             * once. */
            if (n != FOREVER && ticks() - start >= n)
                return 0;
            continue;
        }
        mouse_x = e->x;
        mouse_y = e->y;
        mouse_down = e->buttons & 1;
        mouse_mods = e->mods;
        return 1;
    }
}

void use_event(const struct event *e)
{
    static struct event last;           /* the button before this one */
    static struct window *there;        /* and what it was for */
    static int clicks;
    if (e->type == EV_KEY) {
        press_key(e);
    } else if (e->type == EV_DOWN) {
        struct window *w = window_at(e->x, e->y);
        int dx = e->x - last.x, dy = e->y - last.y;
        int again = w == there && e->when - last.when < 50 &&
                    dx * dx + dy * dy < 16;
        clicks = again ? clicks + 1 : 1;
        last = *e;
        there = w;
        if (has(windows, DIALOG)) {
            if (w == windows)
                click(w, e, clicks);
        } else if (e->y < MENU_HEIGHT) {
            use_menus(e);
        } else {
            click(w, e, clicks);
        }
        /* What was dragged from here hasn't been clicked on. */
        dx = mouse_x - e->x;
        dy = mouse_y - e->y;
        if (dx * dx + dy * dy >= 16)
            there = 0;
    }
}

void next_turn(void)
{
    struct event e;
    wait_event(&e, FOREVER);
    use_event(&e);
}
