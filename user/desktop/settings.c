#include "desktop.h"
#include "disk.h"

/*
 * Settings: what holds for the whole computer. All of it works at once, and
 * is kept in a text file for the next start. kernel/shell.c reads that then,
 * and the desktop itself only the line for the background.
 */

#define PATH    "/settings"
#define LONGEST 4096            /* as in kernel/shell.c: a longer one is
                                 * something else */

enum { KEYBOARD, SOUND, WINDOWS, BACKGROUND, SETTINGS };
static const char *const names[SETTINGS] = {
    "keyboard", "sound", "windows", "background"
};

int background = 3;             /* the same as GREY */
static int now[SETTINGS];       /* what the window shows */
static int unsaved;             /* a bit for each that isn't in the file yet */

/* The patterns on which icons, names and windows look good. */
static const unsigned char grounds[] = { 0, 5, 4, 3, 2, 1, 8, 13, 14, 15 };
#define GROUNDS (int)sizeof(grounds)

#define LAYOUTS 8               /* there is room for so many */
static struct keyboard_layout layouts[LAYOUTS];

/* ---- the file ----------------------------------------------------------- */

static char text[LONGEST + 1];
static int length;
static int foreign;             /* something else has the name of the file */

/* The text is empty if there is no file. 0 if it can't be read. */
static int read_file(void)
{
    static struct dir_entry e;
    int n;
    length = 0;
    foreign = look_up(PATH, &e) && (e.is_dir || e.size > LONGEST);
    if (foreign)
        return 0;
    int fd = open(PATH, O_TRY);
    if (fd < 0)
        return fd == E_MISSING;
    while ((n = read(fd, text + length, (int)sizeof(text) - length)) > 0)
        length += n;
    close(fd);
    return length <= LONGEST;
}

/* What a word in the file means, or -1 if that makes no sense. */
static int value_of(int which, const char *word)
{
    if (which == BACKGROUND) {
        int value = parse_count(word), i = 0;
        while (i < GROUNDS && grounds[i] != value)
            i++;
        return i < GROUNDS ? value : -1;
    }
    if (which == KEYBOARD) {
        for (int i = 0; i < LAYOUTS; i++)
            if (strcmp(word, layouts[i].name) == 0)
                return i;
        return -1;
    }
    return strcmp(word, "yes") == 0 || strcmp(word, "on") == 0 ? 1 :
           strcmp(word, "no") == 0 || strcmp(word, "off") == 0 ? 0 : -1;
}

/* Read the line that begins at text[i]. *which is SETTINGS if it isn't about
 * one of them. Returns where the next one begins. */
static int next_line(int i, int *which, int *value)
{
    char words[2][12];          /* what is cut off is no setting either */
    int word = 0, n = 0;
    memset(words, 0, sizeof(words));
    for (; i < length && text[i] != '\n'; i++) {
        if (text[i] == ' ' || text[i] == '\t' || text[i] == '\r') {
            word += n > 0;
            n = 0;
        } else if (word > 1) {
            words[1][0] = '\0';         /* that's one too many */
        } else if (n < (int)sizeof(words[0]) - 1) {
            words[word][n++] = text[i];
        }
    }
    *which = 0;
    while (*which < SETTINGS && strcmp(words[0], names[*which]))
        ++*which;
    *value = value_of(*which, words[1]);
    return min(i + 1, length);
}

/* What the file says, or -1. The last line about it counts. */
static int in_file(int which)
{
    int found = -1, line = 1, about, value;
    if (read_file())
        for (int i = 0; i < length; line++) {
            i = next_line(i, &about, &value);
            if (about == which && value >= 0)
                found = value;
            /* About all others, the shell has said so at the start. Ctrl-L
             * has it show its line again, below this one. */
            else if (about == which && which == BACKGROUND) {
                printf("\n%s: line %d makes no sense\n", PATH, line);
                if (!running_in_terminal())
                    console_type("\f", 1);
            }
        }
    forget();
    return found;
}

/* Put the line for it there, and return its length. */
static int write_line(char *to, int which)
{
    char line[32];
    int value = now[which];
    snprintf(line, sizeof(line), "%s %s\n", names[which],
             which == KEYBOARD ? layouts[value].name :
             which == SOUND ? value ? "on" : "off" : value ? "yes" : "no");
    if (which == BACKGROUND)
        snprintf(line, sizeof(line), "%s %d\n", names[which], value);
    memcpy(to, line, strlen(line));
    return (int)strlen(line);
}

/* Write what has been changed into its line. All other lines stay, as people
 * may have written them. */
static int save(void)
{
    static char new[LONGEST + SETTINGS * 32];
    int n = 0, left = unsaved, which, value;
    if (!read_file())
        return 0;
    for (int i = 0, next; i < length; i = next) {
        next = next_line(i, &which, &value);
        if (which == SETTINGS || !(unsaved & 1 << which)) {
            memcpy(new + n, text + i, (size_t)(next - i));
            n += next - i;
        } else if (left & 1 << which) {         /* not twice */
            n += write_line(new + n, which);
            left &= ~(1 << which);
        }
    }
    if (n && new[n - 1] != '\n')
        new[n++] = '\n';
    for (which = 0; which < SETTINGS; which++)
        if (left & 1 << which)
            n += write_line(new + n, which);
    foreign = n > LONGEST;
    int fd = foreign ? -1 : open(PATH, O_WRONLY);
    if (fd < 0)
        return 0;
    write(fd, new, n);
    if (close(fd) < 0)
        return 0;
    unsaved = 0;
    return 1;
}

void load_settings(void)
{
    /* If it couldn't be saved, the kernel has kept it for the time after the
     * text screen. */
    int kept = setting(SET_NOTE, -1);
    int value = kept > 0 ? kept - 1 : in_file(BACKGROUND);
    if (kept > 0)
        unsaved = 1 << BACKGROUND;
    if (value >= 0)
        background = value;
}

/* ---- the window --------------------------------------------------------- */

#define WIDTH  335
#define HEIGHT 226
#define MARGIN 16
#define SWATCH 24
#define MARK   12               /* a round or square one, with its name */

/* What can be clicked on. */
struct item {
    int which, value;
    struct rect r;
    const char *name;
};
static struct item items[GROUNDS + LAYOUTS + 2];
static int count;
static const struct item *pressed;

static void add(int which, int value, int x, int y, const char *name)
{
    struct item *i = &items[count++];
    *i = (struct item){ which, value, { x, y, SWATCH, SWATCH }, name };
    if (which != BACKGROUND) {
        i->r.w = MARK + 6 + text_width(SYSTEM, name);
        i->r.h = SYSTEM_HEIGHT;
    }
}

static void arrange(void)
{
    if (count)
        return;
    for (int i = 0; i < GROUNDS; i++)
        add(BACKGROUND, grounds[i], MARGIN + i * 31, 34, 0);
    for (int i = 0; i < LAYOUTS && keyboard_layout(i, &layouts[i]) >= 0; i++)
        add(KEYBOARD, i, MARGIN + i / 4 * 148, 100 + i % 4 * 16,
            layouts[i].country);
    add(SOUND, 1, MARGIN, 180, "Sound");
    add(WINDOWS, 1, MARGIN, 198, "Start with the windows");
}

/* Only its mark tells whether it is chosen or pressed. */
static void draw_item(const struct item *i)
{
    int on = now[i->which] == i->value, down = i == pressed;
    int x = i->r.x, y = i->r.y;
    if (i->which == BACKGROUND) {
        if (on || down) {
            fill(x - 3, y - 3, SWATCH + 6, SWATCH + 6, on ? BLACK : GREY);
            fill(x - 1, y - 1, SWATCH + 2, SWATCH + 2, WHITE);
        }
        fill(x, y, SWATCH, SWATCH, PATTERN + i->value);
        frame(x, y, SWATCH, SWATCH);
        return;
    }
    draw_text(SYSTEM, x + MARK + 6, y, i->name, BLACK);
    y += 1;
    if (i->which == KEYBOARD) {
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
    draw_text(SYSTEM, MARGIN, 10, "Background", BLACK);
    draw_text(SYSTEM, MARGIN, 78, "Keyboard", BLACK);
    fill(MARGIN, 70, w->w - 2 * MARGIN, 1, GREY);
    fill(MARGIN, 172, w->w - 2 * MARGIN, 1, GREY);
    for (int i = 0; i < count; i++)
        draw_item(&items[i]);
}

static void change(int which, int value)
{
    static const char other[] =
        "\nSomething else on the disk is called “settings”.";
    static int told;            /* that nothing can be saved */
    char all[300];
    now[which] = value;
    if (which == KEYBOARD) {
        setting(SET_KEYBOARD, value);
    } else if (which == SOUND) {
        setting(SET_SOUND, value);
    } else if (which == BACKGROUND) {
        background = value;
        redraw_screen(0, 0, SCREEN_W, SCREEN_H);
    }
    unsaved |= 1 << which;
    forget();
    int saved = save();
    setting(SET_NOTE, unsaved & 1 << BACKGROUND ? background + 1 : 0);
    if (saved) {
        told = 0;
    } else if (!told) {
        told = 1;
        snprintf(all, sizeof(all), "The settings can't be saved. What you "
                 "choose lasts only until the computer is switched off.%s",
                 foreign ? other : "");
        complain(all);
    }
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
    int which = item->which, kept = now[which];
    /* The shell may have set another keyboard than the one in the file. A
     * click keeps that, too. */
    if (which == KEYBOARD)
        kept = max(in_file(which), 0);
    if (which == SOUND || which == WINDOWS)
        change(which, !now[which]);
    else if (item->value != now[which] || item->value != kept)
        change(which, item->value);
}

/* As if it was a dialog. */
static void key(struct window *w, int key, const struct event *e)
{
    (void)e;
    if (key == '\n' || key == 27)
        close_window(w);
}

/* The shell can change the keyboard, and the file. */
static void look(void)
{
    static unsigned seen = 0xFFFFFFFF;  /* disk_changes at the last look */
    now[KEYBOARD] = setting(SET_KEYBOARD, -1);
    now[SOUND] = setting(SET_SOUND, -1);
    now[BACKGROUND] = background;
    if (seen != machine.disk_changes && !(unsaved & 1 << WINDOWS))
        now[WINDOWS] = in_file(WINDOWS) == 1;
    seen = machine.disk_changes;
}

static void tick(struct window *w)
{
    int before[SETTINGS];
    memcpy(before, now, sizeof(now));
    look();
    if (memcmp(before, now, sizeof(now)))
        redraw(w);
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key, .tick = tick,
};

void open_settings(void)
{
    if (raise_window(&kind))
        return;
    arrange();
    look();
    open_window(&kind, "Settings", WIDTH, HEIGHT, 0);
}
