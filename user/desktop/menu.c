#include "desktop.h"

/* The menu bar. */

#define ROW    16
#define MARGIN 16               /* at the left of a menu's rows, for a tick */

struct item {
    const char *name;           /* null for a line between two groups; see
                                 * label_of */
    char key;                   /* with Ctrl */
    int command;
};

#define LINE { 0, 0, DO_NOTHING }

static struct item octopus_menu[2 + 10] = {
    { "About OctoOS…", 0, DO_ABOUT }, LINE,
    /* and up to ten applications */
};
static const struct item file_menu[] = {
    { "New Folder", 'N', DO_NEW }, { "Open", 'O', DO_OPEN },
    { "Close", 'W', DO_CLOSE }, LINE, { "Save", 'S', DO_SAVE },
    { "Save As…", 0, DO_SAVE_AS }, LINE, { "Get Info", 'I', DO_GET_INFO },
    { "Duplicate", 'D', DO_DUPLICATE }, { "Rename", 'R', DO_RENAME },
    { "Move to Trash", 0, DO_TRASH },
};
static const struct item edit_menu[] = {
    { "Undo", 'Z', DO_UNDO }, { "Redo", 'Y', DO_REDO }, LINE,
    { "Cut", 'X', DO_CUT }, { "Copy", 'C', DO_COPY },
    { "Paste", 'V', DO_PASTE }, { "Select All", 'A', DO_SELECT_ALL },
};
static const struct item view_menu[] = {
    { "as Icons", 0, DO_ICONS }, { "as List", 0, DO_LIST },
};
static const struct item system_menu[] = {
    { "Settings…", 0, DO_SETTINGS }, LINE,
    { "Empty Trash…", 0, DO_EMPTY_TRASH }, LINE,
    { "Text Screen", 0, DO_TEXT_SCREEN }, { "Restart", 0, DO_RESTART },
    { "Shut Down", 0, DO_SHUT_DOWN },
};

#define ITEMS(a) a, sizeof(a) / sizeof(a[0])

static struct menu {
    const char *name;           /* the first one has the octopus */
    const struct item *items;
    int count;
    int x, w;                   /* its title in the bar */
} menus[] = {
    { "", octopus_menu, 2, 0, 0 },
    { "File", ITEMS(file_menu), 0, 0 }, { "Edit", ITEMS(edit_menu), 0, 0 },
    { "View", ITEMS(view_menu), 0, 0 }, { "System", ITEMS(system_menu), 0, 0 },
};
#define MENUS (int)(sizeof(menus) / sizeof(menus[0]))

int menu_is_open;
static struct menu *lit;        /* its title is inverted, and it is open if
                                 * menu_is_open */
static int chosen;              /* a row of it, or -1 */

/* ---- where things are --------------------------------------------------- */

static void arrange(void)
{
    int x = 8;
    for (int i = 0; applications[i].name; i++) {
        struct item *item = &octopus_menu[menus[0].count++];
        item->name = applications[i].name;
        item->command = DO_APPLICATION + i;
    }
    for (int i = 0; i < MENUS; i++) {
        menus[i].x = x;
        menus[i].w = 16 + (i ? text_width(SYSTEM, menus[i].name) - 1
                             : art[OCTOPUS].w);
        x += menus[i].w;
    }
}

/* Ctrl with this letter does the same, unless the active window gets even
 * those keys. */
static char key_for(const struct item *item)
{
    return active->kind->flags & ALL_KEYS ? 0 : item->key;
}

static const char *label_of(const struct item *item)
{
    const char *new = active->kind->new_item;
    return item->command == DO_NEW && new ? new : item->name;
}

/* With its frame, but without the shadow. */
static struct rect box(const struct menu *m)
{
    int width = 0, keys = 0;
    for (int i = 0; i < m->count; i++) {
        const char *name = label_of(&m->items[i]);
        width = max(width, name ? text_width(SYSTEM, name) : 0);
        if (key_for(&m->items[i]))
            keys = 32;
    }
    return (struct rect){ m->x, MENU_HEIGHT - 1, MARGIN + width + keys + 12,
                          m->count * ROW + 2 };
}

static struct menu *title_at(int x, int y)
{
    for (int i = 0; i < MENUS && y < MENU_HEIGHT; i++)
        if (x >= menus[i].x && x < menus[i].x + menus[i].w)
            return &menus[i];
    return 0;
}

/* The row of the open menu that can be chosen there, or -1. */
static int row_at(int x, int y)
{
    struct rect r = box(lit);
    int row = (y - r.y - 1) / ROW;
    if (!inside(&r, x, y) || y == r.y || row >= lit->count ||
        !possible(lit->items[row].command))
        return -1;
    return row;
}

/* ---- drawing ------------------------------------------------------------ */

static void draw_open_menu(void)
{
    struct rect r = box(lit);
    fill(r.x + r.w, r.y + 1, 1, r.h, BLACK);
    fill(r.x + 1, r.y + r.h, r.w, 1, BLACK);
    fill(r.x, r.y, r.w, r.h, WHITE);
    frame(r.x, r.y, r.w, r.h);
    for (int i = 0; i < lit->count; i++) {
        const struct item *item = &lit->items[i];
        int y = r.y + 1 + i * ROW, can = possible(item->command);
        int color = can ? BLACK : GREY;
        if (!item->name) {
            fill(r.x + 1, y + ROW / 2 - 1, r.w - 2, 1, GREY);
            continue;
        }
        if (can == CHECKED)
            draw_text(SYSTEM, r.x + 3, y, "✓", color);
        draw_text(SYSTEM, r.x + MARGIN, y, label_of(item), color);
        if (key_for(item)) {
            char key[] = { '^', key_for(item), 0 };
            draw_text(SYSTEM, r.x + r.w - 26, y, key, color);
        }
        if (i == chosen)
            fill(r.x + 1, y, r.w - 2, ROW, INVERTED);
    }
}

static struct rect time_place(void)
{
    return (struct rect){ SCREEN_W - 60, 1, 50, MENU_HEIGHT - 2 };
}

void redraw_time(void)
{
    struct rect r = time_place();
    redraw_screen(r.x, r.y, r.w, r.h);
}

void draw_menus(void)
{
    struct rect r = time_place();
    char now[8];
    if (!menus[0].w)
        arrange();
    if (is_seen(0, 0, SCREEN_W, MENU_HEIGHT)) {
        fill(0, 0, SCREEN_W, MENU_HEIGHT - 1, WHITE);
        fill(0, MENU_HEIGHT - 1, SCREEN_W, 1, BLACK);
        draw_picture(&art[OCTOPUS], menus[0].x + 8, 3, 0);
        for (int i = 1; i < MENUS; i++)
            draw_text(SYSTEM, menus[i].x + 8, 2, menus[i].name, BLACK);
        snprintf(now, sizeof(now), "%d:%d%d", machine.hour,
                 machine.minute / 10, machine.minute % 10);
        draw_text_in(SYSTEM, r.x, 2, r.w, now, BLACK, RIGHT);
        if (lit)
            fill(lit->x, 1, lit->w, MENU_HEIGHT - 2, INVERTED);
    }
    if (menu_is_open)
        draw_open_menu();
}

/* ---- using them --------------------------------------------------------- */

static void redraw_menu(void)
{
    if (!lit)
        return;
    struct rect r = box(lit);
    redraw_screen(lit->x, 0, lit->w, MENU_HEIGHT);
    if (menu_is_open)
        redraw_screen(r.x, r.y, r.w + 1, r.h + 1);
}

/* None if m is null. */
static void open_menu(struct menu *m)
{
    redraw_menu();
    lit = m;
    menu_is_open = m != 0;
    chosen = -1;
    redraw_menu();
}

static void choose(int row)
{
    struct rect r = box(lit);
    if (row == chosen)
        return;
    if (chosen >= 0)
        redraw_screen(r.x, r.y + 1 + chosen * ROW, r.w, ROW);
    if (row >= 0)
        redraw_screen(r.x, r.y + 1 + row * ROW, r.w, ROW);
    chosen = row;
}

/* The next row above or below that can be chosen, or the next menu. */
static void use_arrows(int key)
{
    int step = key == KEY_UP ? -1 : 1, row = chosen;
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        step = key == KEY_LEFT ? MENUS - 1 : 1;
        open_menu(&menus[(lit - menus + step) % MENUS]);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        for (int i = 0; i < lit->count; i++) {
            row = row < 0 && step < 0 ? lit->count - 1
                                      : (row + step + lit->count) % lit->count;
            if (possible(lit->items[row].command))
                break;
        }
        if (possible(lit->items[row].command))
            choose(row);
    }
}

/* Follow the mouse until something is chosen, or nothing. A menu stays open
 * when the button is let go where it has been pressed, on the title. */
void use_menus(const struct event *first)
{
    struct event e = *first;
    struct menu *title = title_at(e.x, e.y);
    int just_opened = 1, done = 0, key;
    if (!title)
        return;
    open_menu(title);
    while (!done) {
        wait_event(&e, FOREVER);
        title = title_at(e.x, e.y);
        switch (e.type) {
        case EV_KEY:
            key = key_of(&e);
            done = key == 27 || key == '\n';
            if (key == 27)
                choose(-1);
            use_arrows(key);
            break;
        case EV_DOWN:
            if (title == lit)
                done = 1;
            /* fall through */
        case EV_MOVE:
            if (title && title != lit) {
                open_menu(title);
                just_opened = e.buttons & 1;
            }
            choose(row_at(e.x, e.y));
            break;
        case EV_UP:
            choose(row_at(e.x, e.y));
            done = !(title && just_opened);
            just_opened = 0;
            break;
        }
    }

    int row = chosen;
    int command = row < 0 ? DO_NOTHING : lit->items[row].command;
    for (int i = 0; i < 4 && command; i++) {
        choose(i % 2 ? row : -1);
        refresh();
        sleep(4);
    }
    open_menu(0);
    if (command)
        do_command(command);
}

void menu_key(int letter)
{
    for (int i = 0; i < MENUS; i++) {
        for (int k = 0; k < menus[i].count; k++) {
            const struct item *item = &menus[i].items[k];
            if (item->key != letter || !possible(item->command))
                continue;
            /* The title shows which menu it was. */
            lit = &menus[i];
            redraw_menu();
            refresh();
            sleep(5);
            redraw_menu();
            lit = 0;
            do_command(item->command);
            return;
        }
    }
}
