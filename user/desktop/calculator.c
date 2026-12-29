#include "desktop.h"
#include "../math.h"

/* Calculator: for the desk, not for formulas: every key works at once, so
 * that 2 + 3 * 4 is 20. */

#define KEY_W  30
#define KEY_H  22
#define GAP    6
#define EDGE   9
#define SCREEN 24               /* its height */
#define DIGITS 12

static const struct {
    char key;                   /* on the keyboard */
    const char *name;
    int row, column, width;
} keys[] = {
    { 'c', "C", 0, 0, 1 }, { '~', "±", 0, 1, 1 }, { '\b', "←", 0, 2, 1 },
    { '/', "÷", 0, 3, 1 },
    { '7', "7", 1, 0, 1 }, { '8', "8", 1, 1, 1 }, { '9', "9", 1, 2, 1 },
    { '*', "×", 1, 3, 1 },
    { '4', "4", 2, 0, 1 }, { '5', "5", 2, 1, 1 }, { '6', "6", 2, 2, 1 },
    { '-', "−", 2, 3, 1 },
    { '1', "1", 3, 0, 1 }, { '2', "2", 3, 1, 1 }, { '3', "3", 3, 2, 1 },
    { '+', "+", 3, 3, 1 },
    { '0', "0", 4, 0, 2 }, { '.', ".", 4, 2, 1 }, { '=', "=", 4, 3, 1 },
};
#define KEYS (int)(sizeof(keys) / sizeof(keys[0]))

static char shown[32] = "0";
static int typing;              /* shown is a number that is being typed */
static double value;            /* the same, with more digits than are shown */
static int is_new;              /* since the last operator */
static double before;           /* the number on the other side of */
static char waiting;            /* this operator, or 0 */

static struct rect key_place(int i)
{
    return (struct rect){
        EDGE + keys[i].column * (KEY_W + GAP),
        EDGE + SCREEN + GAP + 2 + keys[i].row * (KEY_H + GAP),
        keys[i].width * (KEY_W + GAP) - GAP, KEY_H
    };
}

static void draw(struct window *w)
{
    int width = w->w - 2 * EDGE;
    fill(0, 0, w->w, w->h, GREY);
    fill_round(EDGE, EDGE, width, SCREEN, 4, BLACK);
    fill_round(EDGE + 1, EDGE + 1, width - 2, SCREEN - 2, 3, WHITE);
    /* There is just enough room for -1.23456789012e+100. */
    draw_text_in(SYSTEM, EDGE + 4, EDGE + 4, width - 11, shown, BLACK, RIGHT);
    for (int i = 0; i < KEYS; i++) {
        struct rect r = key_place(i);
        draw_button(&r, keys[i].name, 0);
    }
}

static void show(double v)
{
    char text[DOUBLE_TEXT];
    value = v;
    typing = 0;
    if (isnan(v) || isinf(v)) {
        snprintf(shown, sizeof(shown), "Error");
        waiting = 0;
    } else {
        double_text(text, v == 0 ? 0 : v, 'g', DIGITS);     /* no -0 */
        snprintf(shown, sizeof(shown), "%s", text);
    }
}

/* 50000.01 isn't exact in binary, and that would be seen after - 50000. So a
 * sum keeps no digits that are too small for the larger of the two. */
static double sum(double a, double b)
{
    char text[DOUBLE_TEXT];
    double v = a + b, larger = fabs(a) > fabs(b) ? fabs(a) : fabs(b);
    int digits = 14;
    for (; digits && larger >= 10 * fabs(v); larger /= 10)
        digits--;
    if (!digits || isinf(v))
        return digits ? v : 0;
    double_text(text, v, 'g', digits);
    return strtod(text, 0);
}

static void calculate(void)
{
    double v = value;
    switch (waiting) {
    case '+': v = sum(before, v); break;
    case '-': v = sum(before, -v); break;
    case '*': v = before * v; break;
    case '/': v = v == 0 ? NAN : before / v; break;
    }
    show(v);
    before = v;
}

static void type_digit(char c)
{
    int n = typing ? (int)strlen(shown) : 0, digits = 0;
    for (int i = 0; i < n; i++)
        digits += shown[i] >= '0' && shown[i] <= '9';
    if (c == '.') {
        if (n && strchr(shown, '.'))
            return;
        if (!n)
            shown[n++] = '0';
    } else if (digits >= DIGITS) {
        return;
    } else if (n && strcmp(shown, "0") == 0) {
        n = 0;
    }
    shown[n++] = c;
    shown[n] = '\0';
    typing = is_new = 1;
}

static void use(char c)
{
    int n = (int)strlen(shown);
    switch (c) {
    case 'c':
        waiting = 0;
        show(0);
        break;
    case '\b':
        if (typing)
            shown[n - 1] = '\0';
        if (typing && (n == 1 || strcmp(shown, "-") == 0))
            shown[0] = '0', shown[1] = '\0';
        break;
    case '~':
        if (!typing) {
            show(-value);
        } else if (shown[0] == '-') {
            memmove(shown, shown + 1, (size_t)n);
        } else if (strcmp(shown, "0") != 0) {
            memmove(shown + 1, shown, (size_t)n + 1);
            shown[0] = '-';
        }
        is_new = 1;
        break;
    case '+':
    case '-':
    case '*':
    case '/':
    case '=':
        /* Another operator right after one takes its place. */
        if (is_new || !waiting || c == '=')
            calculate();
        waiting = shown[0] == 'E' || c == '=' ? 0 : c;
        is_new = 0;
        break;
    default:
        type_digit(c);
    }
    if (typing)
        value = strtod(shown, 0);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    (void)clicks;
    (void)mods;
    for (int i = 0; i < KEYS; i++) {
        struct rect r = key_place(i);
        if (inside(&r, x, y) && press(w, &r, BUTTON_RADIUS)) {
            use(keys[i].key);
            redraw(w);
        }
    }
}

static void key(struct window *w, int key, const struct event *e)
{
    (void)e;
    key = key == '\n' ? '=' : key == ',' ? '.' :
          key == 27 || key == 'C' ? 'c' : key;
    for (int i = 0; i < KEYS; i++) {
        struct rect r = key_place(i);
        if (key == keys[i].key) {
            flash(w, &r, BUTTON_RADIUS);
            use(keys[i].key);
            redraw(w);
        }
    }
}

/* Is there a number on the clipboard, and nothing else? A comma is a point, as
 * on the keyboard. */
static int is_number(double *v)
{
    char text[64];
    const char *end;
    snprintf(text, sizeof(text), "%s", clipboard ? clipboard : "");
    for (char *s = text; *s; s++)
        *s = *s == ',' ? '.' : *s;
    *v = strtod(text, &end);
    if (end == text || clipboard_size >= (int)sizeof(text))
        return 0;
    while (*end && strchr(" \t\n", *end))
        end++;
    return !*end;
}

static int can(struct window *w, int command)
{
    double v;
    (void)w;
    return (command == DO_COPY && shown[0] != 'E') ||
           (command == DO_PASTE && is_number(&v));
}

static void command(struct window *w, int command)
{
    double v;
    if (command == DO_COPY)
        set_clipboard(shown, (int)strlen(shown));
    if (command == DO_PASTE && is_number(&v)) {
        show(v);
        is_new = 1;
    }
    redraw(w);
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key, .can = can, .command = command,
};

void open_calculator(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "Calculator", 4 * KEY_W + 3 * GAP + 2 * EDGE,
                    EDGE + SCREEN + 2 + 5 * (KEY_H + GAP) + EDGE, 0);
}
