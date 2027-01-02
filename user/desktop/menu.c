#include "desktop.h"
#include "disk.h"

/* The menu bar, and lists that open like its menus. */

#define ROW       16
#define MARGIN    16            /* at the left of a menu's rows, for a tick */
#define MOST_ROWS 19            /* so many fit on the screen; see `top` */

struct item {
    const char *name;           /* null for a line between two groups; see
                                 * label_of */
    char key;                   /* with Ctrl */
    int command;
};

#define LINE { 0, 0, DO_NOTHING }

static struct item octopus_menu[3 + 10] = {
    { "About OctoOS…", 0, DO_ABOUT }, { "Help", 0, DO_HELP }, LINE,
    /* and up to ten applications */
};
static const struct item file_menu[] = {
    { "New Folder", 'N', DO_NEW }, { "Open", 'O', DO_OPEN },
    { "Close", 'W', DO_CLOSE }, LINE, { "Save", 'S', DO_SAVE },
    { "Save As…", 0, DO_SAVE_AS }, { "Save as PDF…", 'P', DO_SAVE_PDF },
    { "Run", 'G', DO_RUN }, LINE,
    { "Get Info", 'I', DO_GET_INFO }, { "Duplicate", 'D', DO_DUPLICATE },
    { "Rename", 'R', DO_RENAME }, { "Move to Trash", 0, DO_TRASH },
};
static const struct item edit_menu[] = {
    { "Undo", 'Z', DO_UNDO }, { "Redo", 'Y', DO_REDO }, LINE,
    { "Cut", 'X', DO_CUT }, { "Copy", 'C', DO_COPY },
    { "Paste", 'V', DO_PASTE }, { "Select All", 'A', DO_SELECT_ALL }, LINE,
    { "Find…", 'F', DO_FIND }, { "Find Next", 'K', DO_FIND_NEXT },
};
static const struct item view_menu[] = {
    { "as Icons", 0, DO_ICONS }, { "as List", 0, DO_LIST },
    { "by Date", 0, DO_BY_DATE },
};
static const struct item system_menu[] = {
    { "Settings…", 0, DO_SETTINGS }, LINE,
    { "Empty Trash…", 0, DO_EMPTY_TRASH }, LINE,
    { "Text Screen", 0, DO_TEXT_SCREEN }, { "Restart", 0, DO_RESTART },
    { "Shut Down", 0, DO_SHUT_DOWN },
};
static const struct item windows_menu[] = {
    { "Next Window", 'E', DO_NEXT_WINDOW }, LINE,
    /* and all windows */
};

#define ITEMS(a) a, sizeof(a) / sizeof(a[0])

static struct menu {
    const char *name;           /* the first one has the octopus */
    const struct item *items;
    int count;
    int x, w;                   /* its title in the bar */
} menus[] = {
    { "", octopus_menu, 3, 0, 0 },
    { "File", ITEMS(file_menu), 0, 0 }, { "Edit", ITEMS(edit_menu), 0, 0 },
    { "View", ITEMS(view_menu), 0, 0 }, { "System", ITEMS(system_menu), 0, 0 },
    { "Windows", ITEMS(windows_menu), 0, 0 },
};
#define MENUS (int)(sizeof(menus) / sizeof(menus[0]))

/* A window can have a menu of its own in the place of this one. */
#define VIEW (&menus[3])

/* A list to choose from is a menu without a title. */
static struct menu list_menu;
static struct choices list;
static struct rect list_box;

int menu_is_open;
static struct menu *lit;        /* its title is inverted, and it is open if
                                 * menu_is_open */
static int chosen;              /* a row of it, or -1 */
static int top;                 /* its first row to be seen */
static int was_held;            /* it was chosen in one go: press, move, let
                                 * go */

/* ---- where things are --------------------------------------------------- */

/* The window that the menus are for: a dialog has none. */
static struct window *owner(void)
{
    struct window *w = active;
    while (w->kind->flags & DIALOG && w->below)
        w = w->below;
    return w;
}

static void arrange(void)
{
    int x = 8;
    for (int i = 0; i < MENUS; i++) {
        menus[i].x = x;
        menus[i].w = 16 + (i ? text_width(SYSTEM, menus[i].name) - 1
                             : art[OCTOPUS].w);
        x += menus[i].w;
    }
}

static void begin(void)
{
    for (int i = 0; applications[i].name; i++) {
        struct item *item = &octopus_menu[menus[0].count++];
        item->name = applications[i].name;
        item->command = DO_APPLICATION + i;
    }
    arrange();
}

void menus_follow(void)
{
    const char *own = owner()->kind->menu_name, *name = own ? own : "View";
    if (strcmp(name, VIEW->name) == 0)
        return;
    VIEW->name = name;
    arrange();
    redraw_screen(0, 0, SCREEN_W, MENU_HEIGHT);
}

/* Ctrl with this letter does the same, unless the active window gets even
 * those keys. */
static char key_for(const struct item *item)
{
    return active->kind->flags & ALL_KEYS ? 0 : item->key;
}

static const char *label_of(const struct item *item)
{
    const char *own = item->command == DO_NEW ? active->new_item :
                      item->command == DO_SAVE ? active->save_item :
                      item->command == DO_RUN ? active->run_item : 0;
    return own ? own : item->name;
}

static int rows_of(const struct menu *m)
{
    struct own_item item;
    if (m == &list_menu)
        return list.count;
    if (m == VIEW && owner()->kind->menu)
        return owner()->kind->menu(owner(), 0, &item);
    if (m->items != windows_menu)
        return m->count;
    return window_count ? m->count + window_count : 1;  /* without a line */
}

static struct choice choice_at(int row)
{
    struct choice c = { .name = "" };
    list.get(list.data, row, &c);
    return c;
}

static struct item item_at(const struct menu *m, int row)
{
    if (m == &list_menu)
        return (struct item){ choice_at(row).name, 0, DO_NOTHING };
    if (m == VIEW && owner()->kind->menu) {
        struct own_item own = { 0, 0 };
        owner()->kind->menu(owner(), row, &own);
        return (struct item){ own.name, own.key,
                              own.name ? DO_OWN + row : DO_NOTHING };
    }
    if (row < m->count && m->items[row].command == DO_RUN &&
        possible(DO_STOP))
        return (struct item){ "Stop", m->items[row].key, DO_STOP };
    if (row < m->count)
        return m->items[row];
    int place = row - m->count + 1;
    return (struct item){ window_in_menu(place)->title, 0, DO_WINDOW + place };
}

/* 0, 1 or CHECKED. */
static int can_choose(const struct menu *m, int row)
{
    if (m != &list_menu)
        return possible(item_at(m, row).command);
    struct choice c = choice_at(row);
    return c.grey || c.is_title ? 0 : c.on ? CHECKED : 1;
}

/* With its frame, but without the shadow. */
static struct rect box(const struct menu *m)
{
    if (m == &list_menu)
        return list_box;
    int width = 0, keys = 0, rows = rows_of(m);
    for (int i = 0; i < rows; i++) {
        struct item item = item_at(m, i);
        const char *name = label_of(&item);
        int w = name ? text_width(SYSTEM, name) : 0;
        if (key_for(&item))
            keys = 32;
        /* A window has no key, so its name may have that room as well. */
        if (item.command >= DO_OWN && !key_for(&item))
            w = min(w, MENU_ITEM) - keys;
        width = max(width, w);
    }
    return (struct rect){ m->x, MENU_HEIGHT - 1, MARGIN + width + keys + 12,
                          min(rows, MOST_ROWS) * ROW + 2 };
}

static struct menu *title_at(int x, int y)
{
    for (int i = 0; i < MENUS && y < MENU_HEIGHT && lit != &list_menu; i++)
        if (x >= menus[i].x && x < menus[i].x + menus[i].w)
            return &menus[i];
    return 0;
}

/* If there are more rows than fit, an arrow has the place of the first or the
 * last one: -1 if this one is the arrow that points up, 1 for the other, and 0
 * if the row itself is to be seen. */
static int is_arrow(int row)
{
    if (row == top && top > 0)
        return -1;
    return row == top + MOST_ROWS - 1 && row < rows_of(lit) - 1;
}

/* The arrow of the open menu there, or 0. The mouse may also be below it: it
 * easily gets too far. */
static int arrow_at(int x, int y)
{
    struct rect r = box(lit);
    int row = min((y - r.y - 1) / ROW, MOST_ROWS - 1);
    if (y < MENU_HEIGHT || x < r.x || x >= r.x + r.w)
        return 0;
    return is_arrow(top + row);
}

/* The row that can be chosen there, or -1. */
static int row_at(int x, int y)
{
    struct rect r = box(lit);
    int row = top + (y - r.y - 1) / ROW;
    if (!inside(&r, x, y) || y == r.y || y == r.y + r.h - 1 ||
        is_arrow(row) || !can_choose(lit, row))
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
    for (int i = top; i < top + r.h / ROW; i++) {
        struct item item = item_at(lit, i);
        int y = r.y + 1 + (i - top) * ROW, can = can_choose(lit, i);
        int color = can ? BLACK : GREY, margin = MARGIN;
        if (is_arrow(i)) {
            draw_arrow(r.x + MARGIN - 4, y, is_arrow(i) > 0, 0);
            continue;
        }
        if (!item.name) {
            fill(r.x + 1, y + ROW / 2 - 1, r.w - 2, 1, GREY);
            continue;
        }
        struct choice c = { 0 };
        if (lit == &list_menu)
            c = choice_at(i);
        margin += c.indent;
        if (c.is_title) {
            margin = 5;                 /* a name for what follows stands
                                         * out */
            color = BLACK;
        }
        if (can == CHECKED)
            draw_text(SYSTEM, r.x + 3, y, "✓", color);
        draw_text_in(SYSTEM, r.x + margin, y, r.w - margin - 12,
                     label_of(&item), color, LEFT);
        if (key_for(&item)) {
            char key[] = { '^', key_for(&item), 0 };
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
        begin();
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

void redraw_menu(void)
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
    if (m == VIEW && owner()->kind->menu_opens)
        owner()->kind->menu_opens(owner());
    lit = m;
    menu_is_open = m != 0;
    chosen = -1;
    top = 0;
    redraw_menu();
}

static void choose(int row)
{
    struct rect r = box(lit);
    if (row == chosen)
        return;
    if (chosen >= 0)
        redraw_screen(r.x, r.y + 1 + (chosen - top) * ROW, r.w, ROW);
    if (row >= 0)
        redraw_screen(r.x, r.y + 1 + (row - top) * ROW, r.w, ROW);
    chosen = row;
}

/* Show this row at the top, as far as there are enough below it. */
static void scroll_menu(int row)
{
    row = limit(row, 0, rows_of(lit) - MOST_ROWS);
    if (row != top) {
        top = row;
        redraw_menu();
    }
}

/* Choose a row with a key, and show it where no arrow is in its place. */
static void go_to_row(int row)
{
    choose(row);
    scroll_menu(limit(top, row - MOST_ROWS + 2, row - 1));
}

/* The next row above or below that can be chosen, or the next menu. */
static void use_arrows(int key)
{
    int step = key == KEY_UP ? -1 : 1, row = chosen, rows = rows_of(lit);
    if ((key == KEY_LEFT || key == KEY_RIGHT) && lit != &list_menu) {
        step = key == KEY_LEFT ? MENUS - 1 : 1;
        open_menu(&menus[(lit - menus + step) % MENUS]);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        for (int i = 0; i < rows; i++) {
            row = row < 0 && step < 0 ? rows - 1 : (row + step + rows) % rows;
            if (can_choose(lit, row))
                break;
        }
        if (can_choose(lit, row))
            go_to_row(row);
    }
}

/* In a list, which can be long: further away, or the next row that begins with
 * this letter. */
static void use_list_key(int key)
{
    int rows = list.count, row = chosen, step = 1;
    char letter[5] = "";
    if (key == KEY_HOME || key == KEY_PAGE_UP || key == KEY_PAGE_DOWN) {
        row = key == KEY_HOME ? 0 : key == KEY_PAGE_UP ? chosen - MOST_ROWS + 2
                                  : max(chosen, 0) + MOST_ROWS - 2;
    } else if (key == KEY_END) {
        row = rows - 1;
    } else if (key > ' ' && key < KEY_UP) {
        letter[utf8_put((uint32_t)key, letter)] = '\0';
        for (int i = 1; i <= rows; i++) {
            row = (max(chosen, -1) + i) % rows;
            if (can_choose(lit, row) &&
                begins_with(item_at(lit, row).name, letter)) {
                go_to_row(row);
                return;
            }
        }
        return;
    } else {
        return;
    }
    /* The closest one that can be chosen. */
    row = limit(row, 0, rows - 1);
    if (key == KEY_END || key == KEY_PAGE_DOWN)
        step = -1;
    while (row >= 0 && row < rows && !can_choose(lit, row))
        row += step;
    if (row >= 0 && row < rows)
        go_to_row(row);
}

/* Follow the mouse until something is chosen, or nothing. A menu stays open
 * when the button is let go where it has been pressed, on the title, and on an
 * arrow, which moves the rows for as long as the mouse is there. A list does
 * so if the mouse hasn't been moved to another row. Returns the row, or -1. */
static int follow_mouse(struct event e, int just_opened)
{
    struct menu *title;
    int done = 0, arrow = 0, key, in_list = lit == &list_menu;
    int first = row_at(e.x, e.y), steps = 0;
    unsigned next = ticks();            /* when an arrow does its work again */
    struct rect r;
    was_held = just_opened;
    while (!done) {
        int left = (int)(next - ticks());
        if (arrow && left <= 0) {
            scroll_menu(top + arrow * (steps < 100 ? 1 : 4));
            choose(row_at(e.x, e.y));
            arrow = arrow_at(e.x, e.y);
            next = ticks() + (steps++ < 12 ? 7 : 2);
            continue;
        }
        if (!wait_event(&e, arrow ? (unsigned)left : FOREVER))
            continue;
        title = title_at(e.x, e.y);
        switch (e.type) {
        case EV_KEY:
            key = key_of(&e);
            done = key == 27 || key == '\n' || (key == ' ' && in_list);
            if (key == 27)
                choose(-1);
            use_arrows(key);
            if (in_list)
                use_list_key(key);
            arrow = 0;
            break;
        case EV_DOWN:
            just_opened = was_held = 0;
            if (title == lit)
                done = 1;
            /* fall through */
        case EV_MOVE:
            if (title && title != lit) {
                open_menu(title);
                just_opened = e.buttons & 1;
            }
            choose(row_at(e.x, e.y));
            if (in_list && chosen != first)
                just_opened = 0;
            steps = arrow ? steps : 0;
            arrow = arrow_at(e.x, e.y);
            break;
        case EV_UP:
            if (in_list && just_opened) {
                just_opened = was_held = 0;
                break;
            }
            choose(row_at(e.x, e.y));
            arrow = arrow_at(e.x, e.y);
            r = box(lit);
            done = !(title && just_opened) &&
                   !(arrow && inside(&r, e.x, e.y));
            just_opened = 0;
            break;
        }
    }
    return chosen;
}

/* What is chosen blinks twice. */
static void blink(int row)
{
    for (int i = 0; i < 4; i++) {
        choose(i % 2 ? row : -1);
        hold_on(4);
    }
}

void use_menus(const struct event *first)
{
    struct menu *title = title_at(first->x, first->y);
    if (!title)
        return;
    open_menu(title);
    int row = follow_mouse(*first, 1);
    int command = row < 0 ? DO_NOTHING : item_at(lit, row).command;
    if (command)
        blink(row);
    open_menu(0);
    if (command)
        do_command(command);
}

/* As far as possible, the row that is chosen now lies over r. */
static void place_list(const struct rect *r)
{
    int rows = min(list.count, MOST_ROWS), wide = 0, now = max(list.now, 0);
    int h = rows * ROW + 2, low = MENU_HEIGHT + 1, high = SCREEN_H - h - 2;
    for (int i = 0; i < list.count; i++) {
        struct choice c = choice_at(i);
        wide = max(wide, text_width(SYSTEM, c.name) + c.indent);
    }
    wide = limit(MARGIN + wide + 12, r->w + MARGIN - 8, SCREEN_W - 4);
    int above = limit((r->y - low) / ROW, max(now - (list.count - rows), 0),
                      min(now, rows - 1));
    list_box = (struct rect){ limit(r->x + 8 - MARGIN, 1, SCREEN_W - 3 - wide),
                              limit(r->y - above * ROW, low, high), wide, h };
    top = now - above;
}

void choose_from(const struct choices *c, const struct rect *r)
{
    int row, held;
    struct event e = { .type = EV_MOVE };
    list = *c;
    if (list.count < 1)
        return;
    held = mouse_in(active, &e.x, &e.y);
    e.x += active->x - active->across;
    e.y += active->y - active->scroll;
    open_menu(&list_menu);
    place_list(r);
    if (list.now >= 0 && can_choose(lit, list.now))
        chosen = list.now;
    if (chosen >= 0)
        scroll_menu(limit(top, chosen - MOST_ROWS + 2, chosen - 1));
    redraw_menu();
    while ((row = follow_mouse(e, held)) >= 0) {
        if (!list.many)
            blink(row);
        list.choose(list.data, row);
        redraw_menu();
        if (!list.many || was_held)
            break;
        held = 0;
    }
    open_menu(0);
}

void menu_key(int letter)
{
    for (int i = 0; i < MENUS; i++) {
        int rows = &menus[i] == VIEW ? rows_of(VIEW) : menus[i].count;
        for (int k = 0; k < rows; k++) {
            struct item item = item_at(&menus[i], k);
            if (item.key != letter || !possible(item.command))
                continue;
            /* The title shows which menu it was. */
            lit = &menus[i];
            redraw_menu();
            hold_on(5);
            redraw_menu();
            lit = 0;
            do_command(item.command);
            return;
        }
    }
}
