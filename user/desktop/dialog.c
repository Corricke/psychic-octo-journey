#include "desktop.h"

/* Dialogs: a question, and nothing else goes on before it is answered. */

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

static void draw(struct window *w)
{
    const struct dialog *d = w->data;
    draw_picture(&art[d->icon], 18, 14, 0);
    struct rect r = { TEXT_X, TEXT_Y, TEXT_W, MOST_H };
    struct rect before = clip_to(&r);
    draw_paragraph(SYSTEM, r.x, r.y, r.w, d->text, 0);
    clip_back(&before);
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
    if (d->field && inside(&d->field->r, x, y))
        field_click(w, d->field, x, clicks, mods);
}

/* What Esc means: Cancel, or else the last button. */
static int for_esc(const struct dialog *d)
{
    for (int i = 0; i < d->count; i++)
        if (strcmp(d->names[i], "Cancel") == 0)
            return i;
    return d->count - 1;
}

static void key(struct window *w, int key, const struct event *e)
{
    struct dialog *d = w->data;
    if (key == '\n' || key == 27) {
        int i = key == 27 ? for_esc(d) : 0;
        flash(w, &d->buttons[i], BUTTON_RADIUS);
        d->answer = i;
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
        int w = text_width(SYSTEM, name) + 23;
        w = w < 64 ? 64 : w;
        d->buttons[d->count] = (struct rect){ x - w, y, w, BUTTON_HEIGHT };
        x -= w + (d->count ? 12 : 16);
    }
}

static int run(int icon, const char *text, struct field *field,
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
    d.field = field;
    d.answer = -1;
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

int ask(int icon, const char *text, const char *buttons)
{
    return run(icon, text, 0, buttons);
}

int ask_text(int icon, const char *text, char *answer, int size,
             const char *buttons)
{
    static const struct rect place = { TEXT_X + 4, 0, TEXT_W - 8, 16 };
    struct field field;
    field_init(&field, SYSTEM, &place, answer, size);
    caret_now();
    int button = run(icon, text, &field, buttons);
    snprintf(answer, (size_t)size, "%s", field.text);
    return button;
}

void complain(const char *what)
{
    char text[400], why[200];
    int n = last_message(why, sizeof(why));
    while (n > 0 && why[n - 1] == '\n')
        n--;
    why[n > 0 ? n : 0] = '\0';
    snprintf(text, sizeof(text), "%s%s%s", what, *why ? "\n" : "", why);
    ask(CAUTION, text, "OK");
}
