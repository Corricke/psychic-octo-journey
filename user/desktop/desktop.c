#include "desktop.h"
#include "disk.h"
#include "print.h"

/*
 * desktop: windows, menus and icons, and small applications in the windows.
 * This file has the ground with its icons, the commands that don't belong to
 * a window, and the start. desktop.h tells how the rest works.
 */

/* What the first menu offers, besides Notes, BASIC, Paint, Sheet and
 * Web. */
void open_calculator(void);
void open_clock(void);
void open_puzzle(void);
void open_share(void);
void open_terminal(void);

const struct application applications[] = {
    { "BASIC", open_basic },
    { "Calculator", open_calculator },
    { "Clock", open_clock },
    { "Notes", open_notes },
    { "Paint", open_paint },
    { "Puzzle", open_puzzle },
    { "Share", open_share },
    { "Sheet", open_sheets },
    { "Terminal", open_terminal },
    { "Web", open_web },
    { 0, 0 }
};

/* ---- the ground, with the disk and the bin ------------------------------ */

static struct place {
    const char *name, *path;
    int icon, x, y;             /* the icon's square */
} places[] = {
    { "OctoOS", "/", DISK, 462, 8 },
    { "Trash", TRASH, BIN, 462, 268 },
};
#define PLACES (int)(sizeof(places) / sizeof(places[0]))

int background;
static struct window *ground;
static int selected = -1;
static const char *lit;         /* the path of the one that something is held
                                 * over */

void draw_icon(int icon, int x, int y, const char *name, int inverted)
{
    const struct picture *p = &art[icon];
    int w = text_width(SMALL, name) + 3;
    if (w > ICON_NAME_WIDTH)
        w = ICON_NAME_WIDTH;
    int left = x + 16 - w / 2;
    draw_picture(p, x + (32 - p->w) / 2, y + 32 - p->h, inverted);
    fill(left, y + 33, w, SMALL_HEIGHT, WHITE);
    draw_text_in(SMALL, left + 2, y + 33, w - 4, name, BLACK, LEFT);
    if (inverted)
        fill(left, y + 33, w, SMALL_HEIGHT, INVERTED);
}

static void draw(struct window *w)
{
    /* While another window is active, no command is for what is selected
     * here, and it would look like the target of what is dragged there. */
    int shown = w == active ? selected : -1;
    fill(0, 0, w->w, w->h, PATTERN + background);
    for (int i = 0; i < PLACES; i++)
        draw_icon(places[i].icon, places[i].x, places[i].y, places[i].name,
                  i == shown || places[i].path == lit);
}

/* The icon there, or -1. */
static int place_at(int x, int y)
{
    for (int i = 0; i < PLACES; i++) {
        struct rect r = { places[i].x - 4, places[i].y, 40, 45 };
        if (inside(&r, x, y))
            return i;
    }
    return -1;
}

const char *path_on_ground(int x, int y)
{
    int i = window_at(x, y) == ground ? place_at(x, y - ground->y) : -1;
    return i < 0 ? 0 : places[i].path;
}

void light_on_ground(const char *path)
{
    if (path != lit)
        redraw(ground);
    lit = path;
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    (void)mods;
    selected = place_at(x, y);
    redraw(w);
    if (clicks == 2 && possible(DO_OPEN))
        do_command(DO_OPEN);
}

static void key(struct window *w, int key, const struct event *e)
{
    (void)e;
    if (key == '\n' && possible(DO_OPEN)) {
        do_command(DO_OPEN);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        selected = key == KEY_DOWN;
        redraw(w);
    }
}

void look_into_bin(void)
{
    struct dir_entry e;
    unsigned pos = 0;
    places[1].icon = BIN;
    while (places[1].icon == BIN && list_dir(TRASH, &pos, &e) == 1)
        if (!is_dots(e.name))
            places[1].icon = FULL_BIN;
    forget();                   /* it needn't be there */
    redraw(ground);
}

/* Somebody else may have changed something. */
static void tick(struct window *w)
{
    static unsigned seen = 0xFFFFFFFF;  /* disk_changes at the last look */
    (void)w;
    if (seen != machine.disk_changes)
        look_into_bin();
    seen = machine.disk_changes;
}

/* ---- commands ----------------------------------------------------------- */

/* Without a function for them these commands can't be chosen. */
static int can(struct window *w, int command)
{
    switch (command) {
    case DO_NOTHING:
        return 0;
    case DO_ABOUT:
    case DO_HELP:
    case DO_SETTINGS:
    case DO_TEXT_SCREEN:
    case DO_RESTART:
    case DO_SHUT_DOWN:
        return 1;
    case DO_OPEN:
        return w == active && selected >= 0 && open_directory;
    case DO_UNDO:               /* not for a window that has nothing to undo */
    case DO_REDO:
        return w == active && undo_files && can_undo_files(command == DO_REDO);
    case DO_NEW:
        return new_folder != 0;
    case DO_EMPTY_TRASH:
        return places[1].icon == FULL_BIN && empty_trash;
    case DO_NEXT_WINDOW:
        return window_count > 1;
    }
    if (command == DO_WINDOW + active->place)
        return CHECKED;
    return command >= DO_WINDOW ||
           (command >= DO_APPLICATION && command < DO_OWN);
}

/* A program in the Terminal can't be asked whether it has saved everything. */
static int may_end(const char *how)
{
    const char *name = running_in_terminal();
    char text[150], buttons[20];
    if (!name)
        return 1;
    snprintf(text, sizeof(text), "%s is still running in the Terminal. What "
             "it hasn't saved will be lost.", name);
    snprintf(buttons, sizeof(buttons), "Cancel|%s", how);
    return ask(CAUTION, text, buttons) == 1;
}

static void open_help(void)
{
    static const char page[] = "/web/help.html";
    struct dir_entry e;
    if (look_up(page, &e))
        open_page(page);
    else
        ask(CAUTION, "There is no help any more:\n“/web/help.html” isn't on "
            "the disk.", "OK");
    forget();
}

static void command(struct window *w, int command)
{
    (void)w;
    switch (command) {
    case DO_ABOUT:
        open_about();
        break;
    case DO_HELP:
        open_help();
        break;
    case DO_SETTINGS:
        open_settings();
        break;
    case DO_OPEN:
        open_directory(places[selected].path);
        break;
    case DO_UNDO:
    case DO_REDO:
        undo_files(command == DO_REDO);
        break;
    case DO_NEW:
        new_folder();
        break;
    case DO_EMPTY_TRASH:
        empty_trash();
        break;
    case DO_TEXT_SCREEN:
        if (close_all()) {
            /* There, nothing else may tell the way back. Ctrl-L has the shell
             * show its line again, below this one. */
            puts("\nType 'desktop' to go back to the windows.\n");
            if (!running_in_terminal())
                console_type("\f", 1);
            exit(0);
        }
        break;
    case DO_RESTART:
    case DO_SHUT_DOWN:
        if (may_end(command == DO_RESTART ? "Restart" : "Shut Down") &&
            close_all()) {
            power(command == DO_RESTART ? POWER_RESTART : POWER_OFF);
            complain("The computer goes on running.");
        }
        break;
    case DO_NEXT_WINDOW:
        next_window();
        break;
    default:
        if (command >= DO_WINDOW)
            activate(window_in_menu(command - DO_WINDOW));
        else
            applications[command - DO_APPLICATION].open();
    }
}

static const struct window_kind ground_kind = {
    .flags = GROUND, .draw = draw, .click = click, .key = key, .tick = tick,
    .can = can, .command = command,
};

/* The active window comes first, then the ground, for what it can do at any
 * time. */
int possible(int command)
{
    struct printing p;
    int answer = 0;
    if (command == DO_CLOSE)
        return active != ground;
    if (command == DO_FIND || command == DO_FIND_NEXT)
        return active->kind->find && (command == DO_FIND || has_word());
    if (command == DO_SAVE_PDF)
        return active->kind->print && active->kind->print(active, &p);
    if (active != ground && active->kind->can)
        answer = active->kind->can(active, command);
    return answer ? answer : can(ground, command);
}

void do_command(int what)
{
    if (what == DO_CLOSE)
        close_window(active);
    else if (what == DO_SAVE_PDF && possible(what))
        save_as_pdf(active);
    else if ((what == DO_FIND || what == DO_FIND_NEXT) && possible(what))
        find_word(active, what == DO_FIND_NEXT);
    else if (active != ground && active->kind->can &&
             active->kind->can(active, what))
        active->kind->command(active, what);
    else if (can(ground, what))
        command(ground, what);
}

/* ---- the start ---------------------------------------------------------- */

const char *const month_names[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
    "Nov", "Dec"
};

void size_text(char text[24], unsigned kib)
{
    if (kib < 1024)
        snprintf(text, 24, "%u KB", kib);
    else if (kib < 1024 * 1024)
        snprintf(text, 24, "%u.%u MB", kib / 1024, kib % 1024 * 10 / 1024);
    else
        snprintf(text, 24, "%u.%u GB", kib / 1048576,
                 kib % 1048576 / 1024 * 10 / 1024);
}

static void draw_welcome(struct window *w)
{
    (void)w;
    draw_picture(&art[BIG_OCTOPUS], 26, 16, 0);
    draw_text(SYSTEM, 78, 25, "Welcome to OctoOS.", BLACK);
}

/* For a second, or until a key or the button is pressed. */
static void welcome(void)
{
    static const struct window_kind kind = {
        .flags = DIALOG, .draw = draw_welcome,
    };
    struct window *w = open_window(&kind, "", 230, 64, 0);
    struct event e;
    unsigned end = ticks() + SECOND;
    int left;
    if (!w)
        return;
    while ((left = (int)(end - ticks())) > 0)
        if (wait_event(&e, (unsigned)left) &&
            (e.type == EV_KEY || e.type == EV_DOWN))
            break;
    close_window(w);
}

/* What the start has said about the disk was only to be seen for a moment. */
static void tell_about_disk(void)
{
    static char text[7000];
    static const char more[] = "and more, on the Text Screen";
    const int size = (int)(sizeof(text) - sizeof(more));
    snprintf(text, sizeof(text), "Found on the disk at the start:\n");
    const int first = (int)strlen(text);
    int end = first + disk_report(text + first, size - first);
    if (end <= first)
        return;
    while (!has_room(text)) {           /* one line less */
        do
            end--;
        while (text[end - 1] != '\n');
        if (end == first)
            break;
        memcpy(text + end, more, sizeof(more));
    }
    ask(CAUTION, text, "OK");
}

int main(const char *args)
{
    (void)args;
    if (screen_take(1) < 0) {
        puts("the desktop is running already, or this computer can't show "
             "it\n");
        return 1;
    }
    load_fonts();
    load_art();
    machine_info(&machine);
    background = setting(SET_BACKGROUND, -1);
    ground = open_window(&ground_kind, "", SCREEN_W, SCREEN_H - MENU_HEIGHT,
                         0);
    if (!ground)
        return 1;
    redraw_screen(0, 0, SCREEN_W, SCREEN_H);
    welcome();
    tell_about_disk();
    if (first_start())
        open_help();
    for (;;)
        next_turn();
}
