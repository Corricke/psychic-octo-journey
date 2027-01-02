#include "desktop.h"
#include "disk.h"

/* Dialogs: questions, and how far work is that takes long. */

#define WIDTH   344
#define TEXT_X  64              /* the icon is at the left of it */
#define TEXT_W  (WIDTH - TEXT_X - 20)
#define TEXT_Y  12
/* With more lines there would be no room for the buttons on the screen. */
#define MOST_H  (13 * SYSTEM_HEIGHT)
#define BUTTONS 4

struct dialog {
    int icon;
    const char *text;
    char *folder;               /* or null: a list to choose it from, */
    int list_y;                 /* there */
    struct field *field;        /* or null */
    int count;
    char names[BUTTONS][32];
    struct rect buttons[BUTTONS];
    int answer;                 /* -1: none yet */
};

void draw_button(const struct rect *r, const char *name, int first)
{
    if (first) {
        fill_round(r->x - 4, r->y - 4, r->w + 8, r->h + 8, BUTTON_RADIUS + 4,
                   BLACK);
        fill_round(r->x - 1, r->y - 1, r->w + 2, r->h + 2, BUTTON_RADIUS + 1,
                   WHITE);
    }
    fill_round(r->x, r->y, r->w, r->h, BUTTON_RADIUS, BLACK);
    fill_round(r->x + 1, r->y + 1, r->w - 2, r->h - 2, BUTTON_RADIUS - 1,
               WHITE);
    draw_text_in(SYSTEM, r->x, r->y + (r->h - 9) / 2 - 3, r->w, name, BLACK,
                 CENTER);
}

/* As wide as its name, so that what follows goes on like a sentence. */
#define LIST_MOST (TEXT_W - 30)
static struct rect list_of(const struct dialog *d)
{
    int w = text_width(SYSTEM, name_of(d->folder)) + 36;
    return (struct rect){ TEXT_X, d->list_y, limit(w, 80, LIST_MOST), 19 };
}

static void open_list(struct window *w)
{
    struct dialog *d = w->data;
    struct rect r = list_of(d);
    r.x += w->x;
    r.y += w->y;
    choose_folder(d->folder, &r);
    redraw(w);
}

static void draw(struct window *w)
{
    const struct dialog *d = w->data;
    draw_picture(&art[d->icon], 18, 14, 0);
    struct rect r = { TEXT_X, TEXT_Y, TEXT_W, MOST_H };
    struct rect before = clip_to(&r);
    draw_paragraph(SYSTEM, r.x, r.y, r.w, d->text, 0);
    clip_back(&before);
    if (d->folder) {
        r = list_of(d);
        draw_list(&r, r.y + 13, name_of(d->folder), BLACK);
        draw_text(SYSTEM, r.x + r.w + 6, r.y + 1, "as:", BLACK);
    }
    if (d->field) {
        r = d->field->r;
        frame(r.x - 4, r.y - 3, r.w + 8, r.h + 6);
        field_draw(w, d->field);
    }
    for (int i = 0; i < d->count; i++)
        draw_button(&d->buttons[i], d->names[i], i == 0);
}

static void redraw_field(struct window *w)
{
    const struct field *f = ((struct dialog *)w->data)->field;
    if (f)
        redraw_part(w, f->r.x, f->r.y, f->r.w, f->r.h);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct dialog *d = w->data;
    for (int i = 0; i < d->count; i++)
        if (inside(&d->buttons[i], x, y) &&
            press(w, &d->buttons[i], BUTTON_RADIUS))
            d->answer = i;
    if (d->folder) {
        struct rect r = list_of(d);
        if (inside(&r, x, y))
            open_list(w);
    }
    if (d->field && inside(&d->field->r, x, y))
        field_click(w, d->field, x, clicks, mods);
}

/* What Esc means: Cancel or OK, or else the last button. */
static int for_esc(const struct dialog *d)
{
    for (int i = 0; i < d->count; i++) {
        const char *name = d->names[i];
        if (strcmp(name, "Cancel") == 0 || strcmp(name, "OK") == 0)
            return i;
    }
    return d->count - 1;
}

static void key(struct window *w, int key, const struct event *e)
{
    struct dialog *d = w->data;
    if (key == '\n' || key == 27) {
        int i = key == 27 ? for_esc(d) : 0;
        flash(w, &d->buttons[i], BUTTON_RADIUS);
        d->answer = i;
    } else if (d->folder && (key == KEY_UP || key == KEY_DOWN)) {
        open_list(w);           /* as in Web */
    } else if (d->field && field_key(d->field, key, e)) {
        redraw_field(w);
    }
}

static int pointer(struct window *w, int x, int y)
{
    const struct dialog *d = w->data;
    return d->field && inside(&d->field->r, x, y) ? BEAM : ARROW;
}

static const struct window_kind dialog_kind = {
    .flags = DIALOG, .draw = draw, .click = click, .key = key,
    .tick = redraw_field, .pointer = pointer,
};

/* Put the names into the dialog, and the buttons side by side, the first at
 * the right. */
static void add_buttons(struct dialog *d, const char *names, int y)
{
    int x = WIDTH - 20;
    for (d->count = 0; *names && d->count < BUTTONS; d->count++) {
        char *name = d->names[d->count];
        int n = 0;
        for (; *names && *names != '|'; names++)
            if (n + 1 < (int)sizeof(d->names[0]))
                name[n++] = *names;
        if (*names)
            names++;
        int w = max(text_width(SYSTEM, name) + 23, 64);
        d->buttons[d->count] = (struct rect){ x - w, y, w, BUTTON_HEIGHT };
        x -= w + (d->count ? 12 : 16);
    }
}

static int run(int icon, const char *text, char *folder, struct field *field,
               const char *names)
{
    struct dialog d;
    struct window *before = active;
    int h = draw_paragraph(SYSTEM, 0, 0, TEXT_W, text, 1);
    if (h > MOST_H)
        h = MOST_H;
    memset(&d, 0, sizeof(d));
    d.icon = icon;
    d.text = text;
    d.folder = folder;
    d.field = field;
    d.answer = -1;
    if (folder) {
        d.list_y = TEXT_Y + h + 2;
        h += 23;
    }
    if (field) {
        field->r.y = TEXT_Y + h + 9;
        h += 12 + field->r.h;
    }
    h = TEXT_Y + (h < 36 ? 36 : h) + 18;
    add_buttons(&d, names, h);

    struct window *w = open_window(&dialog_kind, "", WIDTH,
                                   h + BUTTON_HEIGHT + 16, &d);
    if (!w)
        return for_esc(&d);
    while (d.answer < 0)
        next_turn();
    close_window(w);
    activate(before);
    return d.answer;
}

int has_room(const char *text)
{
    return draw_paragraph(SYSTEM, 0, 0, TEXT_W, text, 1) <= MOST_H;
}

int ask(int icon, const char *text, const char *buttons)
{
    return run(icon, text, 0, 0, buttons);
}

static int ask_line(int icon, const char *text, char *folder, char *answer,
                    int size, const char *buttons)
{
    static const struct rect place = { TEXT_X + 4, 0, TEXT_W - 8, 16 };
    static struct field field;          /* it would be much for the stack */
    field_init(&field, SYSTEM, &place, answer, size);
    caret_now();
    int button = run(icon, text, folder, &field, buttons);
    snprintf(answer, (size_t)size, "%s", field.text);
    return button;
}

int ask_text(int icon, const char *text, char *answer, int size,
             const char *buttons)
{
    return ask_line(icon, text, 0, answer, size, buttons);
}

int ask_where(const char *text, char *folder, char *answer, int size)
{
    return ask_line(NOTE, text, folder, answer, size, "Save|Cancel");
}

void complain(const char *what)
{
    char text[600];
    const char *why = kernel_says();
    snprintf(text, sizeof(text), "%s%s%s", what, *why ? "\n" : "", why);
    ask(CAUTION, text, "OK");
}

/* ---- work that takes long ----------------------------------------------- */

#define WORK_H   92
#define BAR_Y    36
#define BAR_H    12
#define BUTTON_Y 56
#define PAUSE    5              /* the others get their turn so often */

static const struct rect stop_button = {
    WIDTH - 20 - 64, BUTTON_Y, 64, BUTTON_HEIGHT
};
static const struct rect name_place = {
    TEXT_X, BUTTON_Y + 5, WIDTH - 20 - 64 - 16 - TEXT_X, SMALL_HEIGHT
};

static struct {
    struct window *w, *before;  /* the dialog, once it is there, and what was
                                 * active before */
    int icon, can_stop, stopped;
    char text[NAME_SIZE + 40], name[NAME_SIZE];
    /* 5 million for a disk of 4 GB that is full. That is little enough to
     * calculate without floating point, which not every computer has. */
    int all, done;              /* without what is going on now: */
    int part;
    unsigned count;             /* of files and folders so far, for work
                                 * without a bar */
    unsigned start, began;      /* the work, or 0, and this part of it */
    unsigned shown, last;       /* the dialog, and the last pause */
    unsigned ran;               /* programs, the last time */
} work;

/* How much of the bar is black. */
static int bar_width(void)
{
    return limit(work.done * (TEXT_W - 4) / work.all, 0, TEXT_W - 4);
}

static void draw_work(struct window *w)
{
    (void)w;
    draw_picture(&art[work.icon], 18, 14, 0);
    draw_text_in(SYSTEM, TEXT_X, TEXT_Y, TEXT_W, work.text, BLACK, LEFT);
    if (work.all) {
        frame(TEXT_X, BAR_Y, TEXT_W, BAR_H);
        fill(TEXT_X + 2, BAR_Y + 2, bar_width(), BAR_H - 4, BLACK);
    } else {
        char text[40];
        snprintf(text, sizeof(text), "%u item%s so far", work.count,
                 work.count == 1 ? "" : "s");
        draw_text(SMALL, TEXT_X, BAR_Y, text, BLACK);
    }
    draw_text_in(SMALL, name_place.x, name_place.y, name_place.w, work.name,
                 BLACK, LEFT);
    if (work.can_stop)
        draw_button(&stop_button, "Stop", 0);
}

/* Enter does nothing: it may have been meant for something else. */
static void work_key(struct window *w, int key, const struct event *e)
{
    (void)e;
    if (key == 27 && work.can_stop) {
        flash(w, &stop_button, BUTTON_RADIUS);
        work.stopped = 1;
    }
}

static void work_click(struct window *w, int x, int y, int clicks, int mods)
{
    (void)clicks;
    (void)mods;
    if (work.can_stop && inside(&stop_button, x, y) &&
        press(w, &stop_button, BUTTON_RADIUS))
        work.stopped = 1;
}

static int work_pointer(struct window *w, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    return work.can_stop ? ARROW : WAIT;
}

static const struct window_kind work_kind = {
    .flags = DIALOG | WAITS, .draw = draw_work, .click = work_click,
    .key = work_key, .pointer = work_pointer,
};

void work_says(const char *text, int can_stop)
{
    snprintf(work.text, sizeof(work.text), "%s", text);
    *work.name = '\0';
    work.can_stop = can_stop;
    if (work.w)
        redraw(work.w);
}

void work_begins(int icon, const char *text, int all)
{
    if (!work.start) {
        busy();
        work.start = ticks() | 1;
    }
    work.began = ticks();
    work.icon = icon;
    work.all = all;
    work.done = work.part = work.stopped = 0;
    work.count = 0;
    work_says(text, 1);
}

static int is_stopped(void)
{
    return work.stopped && work.can_stop;
}

/* Let all that has happened do its work. */
static void take_turns(void)
{
    struct event e;
    while (!is_stopped() && wait_event(&e, 0))
        use_event(&e);
}

static void redraw_bar(void)
{
    redraw_part(work.w, TEXT_X, BAR_Y, TEXT_W, BAR_H);
}

/* A dialog that comes and goes at once can't be read. */
int work_ends(void)
{
    if (work.w) {
        work.done += work.part;
        redraw_bar();
        while (!work.stopped && ticks() - work.shown < SECOND / 2) {
            take_turns();
            sleep(PAUSE);
        }
        close_window(work.w);
        activate(work.before);
    }
    work.w = 0;
    work.start = 0;
    return work.stopped;
}

/* Is it time for the dialog? Not if this will be done in a moment, by what was
 * done in the time so far. */
static int takes_long(unsigned now)
{
    int time = (int)(now - work.began);
    return (int)(now - work.start) >= SECOND &&
           (!work.all || !work.can_stop ||
            (time && work.all - work.done > work.done * SECOND / time));
}

/* What is worked on now, unless it's all in the first line: Copying “name”. */
static void set_work_name(const char *path)
{
    char all[NAME_SIZE + 10];
    snprintf(work.name, sizeof(work.name), "%s", name_of(path));
    snprintf(all, sizeof(all), "“%s”", work.name);
    int from = (int)strlen(work.text) - (int)strlen(all);
    if (from > 0 && strcmp(work.text + from, all) == 0)
        *work.name = '\0';
}

int work_goes_on(const char *path, int part)
{
    unsigned now = ticks();
    struct event e;
    work.done += work.part;
    work.part = part;
    work.count++;
    if (!work.w && takes_long(now)) {
        /* What was typed and clicked before isn't meant for this dialog. */
        while (wait_event(&e, 0))
            ;
        work.before = active;
        work.w = open_window(&work_kind, "", WIDTH, WORK_H, 0);
        work.shown = now;
        work.last = now - PAUSE;
    }
    if (work.w && now - work.last >= PAUSE) {
        set_work_name(path);
        redraw_bar();
        redraw_part(work.w, name_place.x, name_place.y, name_place.w,
                    name_place.h);
        take_turns();
        work.last = ticks();
    } else if (now != work.ran) {
        /* Programs also go on between that, and before there is a dialog. */
        hold_on(0);
        work.ran = ticks();
    }
    if (is_stopped())
        work.part = 0;
    return !is_stopped();
}
