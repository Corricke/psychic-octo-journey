#include "desktop.h"
#include "disk.h"

/*
 * Settings: what holds for the whole computer. All of it works at once, and
 * is kept in a text file for the next start. kernel/settings.h tells more
 * about that.
 */

static int now[SETTINGS];       /* what the window shows */

/* The patterns on which icons, names and windows look good. */
static const unsigned char grounds[] = { 0, 5, 4, 3, 2, 1, 8, 13, 14, 15 };
#define GROUNDS (int)sizeof(grounds)

#define LAYOUTS 8               /* there is room for so many */
static struct keyboard_layout layouts[LAYOUTS];

/* ---- the file ----------------------------------------------------------- */

static char text[SETTINGS_MAX + 1];
static int length;
static const char *trouble;     /* why it can't be changed, for a dialog, or
                                 * "" if only the kernel knows */
static const char too_long[] = "\nIt is too long.";

/* The text is empty if there is no file. 0 if it can't be read. */
static int read_file(void)
{
    static struct dir_entry e;
    int n;
    length = 0;
    trouble = "";
    if (look_up(SETTINGS_PATH, &e))
        trouble = e.is_dir ? "\nThere is a folder of that name." :
                  e.size > SETTINGS_MAX ? too_long : "";
    if (*trouble)
        return 0;
    int fd = open(SETTINGS_PATH, O_TRY);
    if (fd < 0)
        return fd == E_MISSING;
    while ((n = read(fd, text + length, (int)sizeof(text) - length)) > 0)
        length += n;
    close(fd);
    return n == 0 && length <= SETTINGS_MAX;
}

/* Two lines are only for the desktop, and the kernel leaves them alone: `view
 * list`, and `help yes`, which a new disk has until its first start. */
#define SET_VIEW (SETTINGS + 1)
#define SET_HELP (SETTINGS + 2)
#define GONE     -1             /* for save: no such line any more */
static const char *const views[] = { "icons", "list", "date" };

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* As settings_line, but it also knows those. */
static int next_line(int *pos, char word[SETTING_SIZE])
{
    int i = *pos, own = 0;
    while (i < length && is_blank(text[i]))
        i++;
    if (length - i > 4 && is_blank(text[i + 4]))
        own = memcmp(text + i, "view", 4) == 0 ? SET_VIEW :
              memcmp(text + i, "help", 4) == 0 ? SET_HELP : 0;
    int which = settings_line(text, length, pos, word);
    return own ? own : which;
}

/* -1 if the word makes no sense. */
static int value_of(int which, const char *word)
{
    for (int i = 0; i < 3 && which == SET_VIEW; i++)
        if (strcmp(word, views[i]) == 0)
            return i;
    if (which == SET_HELP)
        return strcmp(word, "yes") == 0;
    if (which != SET_KEYBOARD)
        return setting_value(which, word);
    for (int i = 0; i < LAYOUTS; i++)
        if (strcmp(word, layouts[i].name) == 0)
            return i;
    return -1;
}

/* How that is at the next start. The last line about it counts. */
static int in_file(int which)
{
    static const int without[SETTINGS + 3] = {
        0, 1, GREY_BACKGROUND, 0, CLOCK_RIGHT
    };
    char word[SETTING_SIZE];
    int found = without[which], value;
    if (read_file())
        for (int i = utf8_mark(text, (unsigned)length); i < length; )
            if (next_line(&i, word) == which &&
                (value = value_of(which, word)) >= 0)
                found = value;
    forget();
    return found;
}

/* Change its line, or add one, or take it out. All others stay, as people may
 * have written them. */
static int save(int which, int value)
{
    static char new[SETTINGS_MAX + 32];
    char line[32], word[SETTING_SIZE];
    if (!read_file())
        return 0;
    int off = value - CLOCK_RIGHT, minutes = off < 0 ? -off : off;
    if (which == SET_BACKGROUND)
        snprintf(word, sizeof(word), "%d", value);
    else if (which == SET_CLOCK)
        snprintf(word, sizeof(word), "%c%d:%d%d", off < 0 ? '-' : '+',
                 minutes / 60, minutes % 60 / 10, minutes % 10);
    else
        snprintf(word, sizeof(word), "%s",
                 which == SET_KEYBOARD ? layouts[value].name :
                 which == SET_VIEW ? views[value] :
                 which == SET_SOUND ? value ? "on" : "off" :
                 value ? "yes" : "no");
    snprintf(line, sizeof(line), "%s %s\n",
             which == SET_VIEW ? "view" : which == SET_HELP ? "help" :
             setting_names[which], word);

    int size = (int)strlen(line), done = value == GONE;
    int i = utf8_mark(text, (unsigned)length), n = i;
    memcpy(new, text, (size_t)n);
    while (i < length) {
        const char *from = text + i;
        if (next_line(&i, word) != which) {
            memcpy(new + n, from, (size_t)(text + i - from));
            n += text + i - from;
        } else if (!done) {             /* not twice */
            memcpy(new + n, line, (size_t)size);
            n += size;
            done = 1;
        }
    }
    if (!done) {
        if (n && new[n - 1] != '\n')
            new[n++] = '\n';
        memcpy(new + n, line, (size_t)size);
        n += size;
    }

    if (n > SETTINGS_MAX) {
        trouble = too_long;
        return 0;
    }
    int fd = open(SETTINGS_PATH, O_WRONLY);
    if (fd < 0)
        return 0;
    write(fd, new, n);
    return close(fd) == 0;
}

int kept_view(void)
{
    return in_file(SET_VIEW);
}

/* If that can't be written, it is only forgotten at the next start. */
void keep_view(int value)
{
    if (value != in_file(SET_VIEW))
        save(SET_VIEW, value);
    forget();
}

/* If the line can't be taken out, the next start would be the first one again:
 * then this isn't one. */
int first_start(void)
{
    int is_first = in_file(SET_HELP) && save(SET_HELP, GONE);
    forget();
    return is_first;
}

/* ---- the window --------------------------------------------------------- */

#define WIDTH  335
#define HEIGHT 255
#define MARGIN 16
#define SWATCH 24
#define CLOCK_Y 228
#define ARROW  18               /* a button for the clock */
#define STEP   30               /* minutes */
#define MARK   12               /* a round or square one, with its name */

/* What can be clicked on. */
struct item {
    int which, value;
    struct rect r;
    const char *name;
};
static struct item items[GROUNDS + LAYOUTS + 4];
static int count;
static const struct item *pressed;

static void add(int which, int value, int x, int y, const char *name)
{
    struct item *i = &items[count++];
    *i = (struct item){ which, value, { x, y, SWATCH, SWATCH }, name };
    if (name) {
        i->r.w = MARK + 6 + text_width(SYSTEM, name);
        i->r.h = SYSTEM_HEIGHT;
    } else if (which == SET_CLOCK) {
        i->r.w = i->r.h = ARROW;
    }
}

static void arrange(void)
{
    if (count)
        return;
    for (int i = 0; i < GROUNDS; i++)
        add(SET_BACKGROUND, grounds[i], MARGIN + i * 31, 34, 0);
    for (int i = 0; i < LAYOUTS && keyboard_layout(i, &layouts[i]) >= 0; i++)
        add(SET_KEYBOARD, i, MARGIN + i / 4 * 148, 100 + i % 4 * 16,
            layouts[i].country);
    add(SET_SOUND, 1, MARGIN, 180, "Sound");
    add(SET_WINDOWS, 1, MARGIN, 198, "Start with the windows");
    add(SET_CLOCK, STEP, MARGIN + 92, CLOCK_Y, 0);
    add(SET_CLOCK, -STEP, MARGIN + 92 + ARROW - 1, CLOCK_Y, 0);
}

/* Only its mark tells whether it is chosen or pressed. */
static void draw_item(const struct item *i)
{
    int on = now[i->which] == i->value, down = i == pressed;
    int x = i->r.x, y = i->r.y;
    if (i->which == SET_BACKGROUND) {
        if (on || down) {
            fill(x - 3, y - 3, SWATCH + 6, SWATCH + 6, down ? GREY : BLACK);
            fill(x - 1, y - 1, SWATCH + 2, SWATCH + 2, WHITE);
        }
        fill(x, y, SWATCH, SWATCH, PATTERN + i->value);
        frame(x, y, SWATCH, SWATCH);
        return;
    }
    if (i->which == SET_CLOCK) {
        frame(x, y, ARROW, ARROW);
        draw_arrow(x, y, i->value < 0, 0);
        if (down)
            fill(x, y, ARROW, ARROW, INVERTED);
        return;
    }
    draw_text(SYSTEM, x + MARK + 6, y, i->name, BLACK);
    y += 1;
    if (i->which == SET_KEYBOARD) {
        int in = 1 + down;
        fill_oval(x, y, MARK, MARK, BLACK);
        fill_oval(x + in, y + in, MARK - 2 * in, MARK - 2 * in, WHITE);
        if (on)
            fill_oval(x + 3, y + 3, MARK - 6, MARK - 6, BLACK);
        return;
    }
    frame(x, y, MARK, MARK);
    if (down)
        frame(x + 1, y + 1, MARK - 2, MARK - 2);
    if (on) {
        draw_line(x, y, x + MARK - 1, y + MARK - 1, 1);
        draw_line(x, y + MARK - 1, x + MARK - 1, y, 1);
    }
}

static void draw(struct window *w)
{
    char time[8];
    snprintf(time, sizeof(time), "%d:%d%d", machine.hour, machine.minute / 10,
             machine.minute % 10);
    draw_text(SYSTEM, MARGIN, CLOCK_Y + 1, "Clock", BLACK);
    draw_text_in(SYSTEM, MARGIN, CLOCK_Y + 1, 84, time, BLACK, RIGHT);
    draw_text(SYSTEM, MARGIN, 10, "Background", BLACK);
    draw_text(SYSTEM, MARGIN, 78, "Keyboard", BLACK);
    fill(MARGIN, 70, w->w - 2 * MARGIN, 1, GREY);
    fill(MARGIN, 172, w->w - 2 * MARGIN, 1, GREY);
    fill(MARGIN, 220, w->w - 2 * MARGIN, 1, GREY);
    for (int i = 0; i < count; i++)
        draw_item(&items[i]);
}

static void change(int which, int value)
{
    static int told;            /* that nothing can be saved */
    char all[300];
    if (which != SET_WINDOWS)
        setting(which, value);
    if (which == SET_BACKGROUND) {
        background = value;
        redraw_screen(0, 0, SCREEN_W, SCREEN_H);
    }
    if (which == SET_CLOCK) {
        machine_info(&machine);
        redraw_time();
    }
    forget();
    int saved = save(which, value);
    if (saved || which != SET_WINDOWS)
        now[which] = value;
    /* Once is enough, unless the click has done nothing at all. */
    if (!saved && (!told || which == SET_WINDOWS)) {
        snprintf(all, sizeof(all),
                 "%s, because the file “settings” can't be written.%s",
                 which == SET_WINDOWS ? "This can't be changed" :
                 "What you choose lasts only until the computer is switched "
                 "off", trouble);
        complain(all);
    }
    told = !saved;
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    int i = 0;
    (void)clicks;
    (void)mods;
    while (i < count && !inside(&items[i].r, x, y))
        i++;
    if (i == count)
        return;
    const struct item *item = &items[i], *on = item;
    do {
        if (on != pressed)
            redraw(w);
        pressed = on;
        i = mouse_held(w, &x, &y);
        on = inside(&item->r, x, y) ? item : 0;
    } while (i);
    pressed = 0;
    redraw(w);
    if (!on)
        return;
    int which = item->which, value = item->value;
    if (which == SET_CLOCK)
        value += now[which];
    else if (which == SET_SOUND || which == SET_WINDOWS)
        value = !now[which];
    /* The shell can change the keyboard and the file. A click on what is
     * chosen now keeps that. */
    else if (value == now[which] && value == in_file(which))
        return;
    if (value >= 0 && value <= CLOCK_MOST)
        change(which, value);
}

/* As if it was a dialog. */
static void key(struct window *w, int key, const struct event *e)
{
    (void)e;
    if (key == '\n' || key == 27)
        close_window(w);
}

static void look(int into_file)
{
    for (int i = 0; i < SETTINGS; i++)
        if (i != SET_WINDOWS)
            now[i] = setting(i, -1);
        else if (into_file)
            now[i] = in_file(i);
}

static void tick(struct window *w)
{
    static unsigned seen;       /* disk_changes at the last look */
    static int minute;
    int before[SETTINGS];
    memcpy(before, now, sizeof(now));
    look(seen != machine.disk_changes);
    seen = machine.disk_changes;
    if (memcmp(before, now, sizeof(now)) || minute != machine.minute)
        redraw(w);
    minute = machine.minute;
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key, .tick = tick,
};

void open_settings(void)
{
    if (raise_window(&kind))
        return;
    arrange();
    look(1);
    open_window(&kind, "Settings", WIDTH, HEIGHT, 0);
}
