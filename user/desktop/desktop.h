#ifndef DESKTOP_H
#define DESKTOP_H

#include "art.h"
#include "draw.h"

/*
 * What the desktop offers to the applications in it. Each of them is one
 * file here that knows nothing of the others: it has a function that opens
 * its window, with a line in the table in desktop.c for it, and a struct
 * window_kind that says what the window does. clock.c is a small example.
 *
 * Everything happens in one loop. It waits for an event, calls the function
 * of the window that it is for, and then draws again what has changed. So a
 * function never draws, except for the ones that are there for that: it
 * changes what the window has to show, and calls redraw.
 */

/* ---- windows ------------------------------------------------------------ */

struct printing;                /* see print.h */

struct window {
    const struct window_kind *kind;
    void *data;                 /* for the application */
    char title[256];            /* cut off with an ellipsis if need be */
    /* Where it draws, on the screen. Its title, header and scroll bar are
     * outside. */
    int x, y, w, h;
    /* A window that scrolls: the height of all that it has to show, and the
     * row of that which is at the top now. Change them with set_total and
     * scroll_to. */
    int total, scroll;
    /* The same for one that also scrolls SIDEWAYS: its width, and the column at
     * the left. See set_wide and scroll_sideways. */
    int wide, across;
    int place;                  /* in the Windows menu, from 1; 0: it isn't
                                 * there */
    /* If they aren't null, the File menu has these for DO_NEW, DO_SAVE and
     * DO_RUN, in the place of New Folder, Save and Run. */
    const char *new_item, *save_item, *run_item;
    struct window *below;
};

/* An item of a window's own menu. The key is for Ctrl, or 0. Without a name it
 * is a line between two groups. A name that is wider than MENU_ITEM loses its
 * middle, as those of windows do. */
#define MENU_ITEM 200           /* dots */
struct own_item {
    const char *name;
    char key;
};

/*
 * The first row of all there is to show has y = 0, also when it isn't in the
 * window now, and the leftmost column has x = 0. These are the coordinates
 * for drawing, clicks and redraw_part. On the screen (x, y) is at
 * w->x + x - w->across, w->y + y - w->scroll.
 */
struct window_kind {
    int flags;
    int min_w, min_h;           /* for one that RESIZES: at least 64 high */
    int line;                   /* a click on an arrow scrolls so far */
    int header;                 /* a part above that doesn't scroll */
    /* For one that scrolls SIDEWAYS, unless it can stop anywhere: the next
     * place from x on where it can, to the right or, if `way` is -1, to the
     * left. */
    int (*stop)(struct window *w, int x, int way);

    /* All of these but draw may be missing. tick and console are called at
     * any moment: they can't open a dialog, and when they close a window it
     * may refuse, because somebody is using it. */
    void (*draw)(struct window *w);             /* on white ground */
    /* It is as wide as the window, scroll bar and all. */
    void (*draw_header)(struct window *w, int width);
    void (*click)(struct window *w, int x, int y, int clicks, int mods);
    /* The same in the header, whose upper left dot is at 0, 0. */
    void (*click_header)(struct window *w, int x, int y, int clicks,
                         int mods);
    void (*key)(struct window *w, int key, const struct event *e);
    void (*tick)(struct window *w);             /* twice in a second */
    void (*console)(struct window *w);          /* EV_CONSOLE has come */
    /* For work that goes on by itself, such as that of a program: do some of
     * it, for a millisecond or so. This is called whenever there is nothing
     * else to do, whatever the user holds or drags. Returns in how many ticks
     * it wants to be called again, 0 for at once or FOREVER; it may be called
     * earlier. The same holds for it as for tick. */
    unsigned (*run)(struct window *w);
    void (*resized)(struct window *w);
    /* Before it is closed: ask what to do with changes. 0 if it has to stay
     * open. */
    int (*may_close)(struct window *w);
    void (*close)(struct window *w);            /* it is: free data */
    /* Is this command possible now? With CHECKED the menu shows a tick. */
    int (*can)(struct window *w, int command);
    void (*command)(struct window *w, int command);
    int (*pointer)(struct window *w, int x, int y);     /* ARROW, BEAM... */
    int (*pointer_header)(struct window *w, int x, int y);
    /* A menu of its own: it has the place of View while this window is active,
     * also if a dialog is in front of it. Returns how many items there are, and
     * puts the one in this row, from 0 on, into *item. They are the commands
     * DO_OWN + 0, DO_OWN + 1 and so on, for can and command. */
    const char *menu_name;
    int (*menu)(struct window *w, int row, struct own_item *item);
    /* This menu is about to open: as long as it is, nothing in it changes. */
    void (*menu_opens)(struct window *w);
    /* Select the next place where this word is, after what is selected now, and
     * show it. Behind the last one the first one follows. Small and capital
     * letters are the same. See FOUND. */
    int (*find)(struct window *w, const char *word);
    /* How it goes on paper, for Save as PDF. 0 if there is nothing now. */
    int (*print)(struct window *w, struct printing *p);
};

enum {
    NOT_FOUND, FOUND,
    FOUND_SAME                  /* the only place is selected already. Then
                                 * keep_in_sight can say where that is */
};

#define SCROLLS  1              /* has a scroll bar */
#define RESIZES  2              /* and below that, not without it, a box to
                                 * change its size */
#define ALL_KEYS 4              /* even those of the menus */
#define BY_LINES 32             /* a line at the top is never cut: w->scroll
                                 * is a multiple of kind->line */
#define SIDEWAYS 128            /* and below that, not without it, a second
                                 * scroll bar at its foot */
#define DIALOG   8              /* for dialog.c: nothing else can be used */
#define GROUND   16             /* for desktop.c: below all others */
#define WAITS    64             /* a dialog that nobody has to answer: around
                                 * it, the pointer is the clock */

/* From the top one down to the ground, where the icons are. The active one
 * gets the keys and the commands of the menus. It is the top one, or the
 * ground. */
extern struct window *windows, *active;

/* w and h are for the part that it draws in, as in struct window. */
struct window *open_window(const struct window_kind *kind, const char *title,
                           int w, int h, void *data);
/* For an application with one window: is there one of that kind? Then it
 * comes to the front. */
int raise_window(const struct window_kind *kind);
int close_window(struct window *w);     /* 0 if it has refused */
int close_all(void);                    /* or none, if one refuses */
void activate(struct window *w);
void set_title(struct window *w, const char *title);
/* Another size for what it draws in. If need be it moves, so that all of it
 * can be seen. */
void set_size(struct window *w, int width, int height);

void redraw(struct window *w);          /* with its header */
void redraw_part(struct window *w, int x, int y, int width, int height);
void redraw_header(struct window *w, const struct rect *r);
void set_total(struct window *w, int total);
void scroll_to(struct window *w, int y);
void scroll_into_view(struct window *w, int y, int height);
void set_wide(struct window *w, int wide);
void scroll_sideways(struct window *w, int x);

struct window *window_at(int x, int y); /* a place on the screen */

/* ---- the mouse ---------------------------------------------------------- */

/* In a function for a click: wait until the mouse moves, and get its place in
 * the window. 0 when the button has been let go. It also returns now and then
 * without a move, so that a selection can scroll the window: see
 * scroll_into_view. */
int mouse_held(struct window *w, int *x, int *y);

/* Whether Shift, Ctrl or Alt were held with that: MOD_SHIFT and so on. */
extern int mouse_mods;

/* The same without waiting: where is it now, and is the button down? */
int mouse_in(const struct window *w, int *x, int *y);

/* The same for a thing to press, such as a button: it is inverted while the
 * mouse is on it. 1 if that is where the button was let go. */
int press(struct window *w, const struct rect *r, int radius);
int press_header(struct window *w, const struct rect *r);
/* A key of the keyboard does the same as this button: show that. */
void flash(struct window *w, const struct rect *r, int radius);

/* Up to 32 grey outlines over everything, in the coordinates of the screen:
 * what is being dragged. None if n is 0. */
void show_outlines(const struct rect *r, int n);

/* This takes a while: show the clock until the next event. */
void busy(void);

/* ---- keys --------------------------------------------------------------- */

/* Others are their character: '\n' is Enter, '\b' the one that deletes to the
 * left, 27 Esc. A letter with Ctrl is a menu's command, or nothing; with
 * ALL_KEYS and in dialogs it comes as '\1' to '\32'. */
enum {
    KEY_UP = 0x110000, KEY_DOWN, KEY_RIGHT, KEY_LEFT, KEY_HOME, KEY_END,
    KEY_DELETE, KEY_PAGE_UP, KEY_PAGE_DOWN,
};

/* ---- the commands of the menus ------------------------------------------ */

enum {
    DO_NOTHING, DO_ABOUT, DO_HELP,
    DO_NEW, DO_OPEN, DO_CLOSE, DO_SAVE, DO_SAVE_AS, DO_SAVE_PDF, DO_RUN,
    DO_GET_INFO,
    DO_DUPLICATE, DO_RENAME, DO_TRASH,
    DO_UNDO, DO_REDO, DO_CUT, DO_COPY, DO_PASTE, DO_SELECT_ALL,
    DO_FIND, DO_FIND_NEXT,
    DO_ICONS, DO_LIST, DO_BY_DATE,      /* see view in files.c */
    DO_SETTINGS, DO_EMPTY_TRASH, DO_TEXT_SCREEN, DO_RESTART, DO_SHUT_DOWN,
    DO_NEXT_WINDOW,
    DO_STOP,                    /* if it is possible, the menu has it in the
                                 * place of DO_RUN */
    DO_APPLICATION,             /* + its place in the table */
    DO_OWN = DO_APPLICATION + 100,      /* + the row in the window's own menu,
                                         * of which there are at most 200 */
    DO_WINDOW = DO_OWN + 200,           /* + its place: to the front */
};
#define CHECKED 2

int possible(int command);      /* 0, 1 or CHECKED */
void do_command(int command);

/* ---- dialogs ------------------------------------------------------------ */

/* These return when they have been answered. The buttons are given as
 * "Save|Don't Save|Cancel": the first is for Enter, and Esc means Cancel or OK,
 * or else the last one. So Cancel comes first where Enter would be dangerous.
 * The answer is 0 for the first, and so on. The icon is NOTE, CAUTION or
 * STOP. There is room for 13 lines of text; what goes on isn't shown. */
int ask(int icon, const char *text, const char *buttons);
int has_room(const char *text);         /* or is it longer? */
/* The same with a line to type in. answer has size bytes, and its contents
 * are there to begin with. */
int ask_text(int icon, const char *text, char *answer, int size,
             const char *buttons);
/* The same for something to be saved, with Save and Cancel: text in FOLDER as:
 * and the folder, which has all PATH_SIZE bytes, can be changed there. */
int ask_where(const char *text, char *folder, char *answer, int size);
/* If its height isn't 0, dialogs leave this part of the screen free as far as
 * there is room: what they are about. */
extern struct rect keep_in_sight;
/* Something didn't work: with what the kernel has said about it, if anything,
 * in plain words. */
void complain(const char *what);

/* ---- finding a word ----------------------------------------------------- */

/* Ask for a word, or take the last one again, and have the window find it. All
 * windows share that word. */
void find_word(struct window *w, int again);
int has_word(void);

/* ---- a list to choose from ---------------------------------------------- */

struct choice {
    const char *name;
    int on;                     /* it has a tick */
    int grey, is_title;         /* it can't be chosen; and it is only a name
                                 * for what follows */
    int indent;                 /* so many dots further to the right */
};
/* The list opens over everything, like a menu. */
struct choices {
    int count;
    int now;                    /* the one that is chosen, or -1: it lies over
                                 * the place where the list opens */
    int many;                   /* each choice only changes this one, and the
                                 * list stays */
    void (*get)(void *data, int i, struct choice *c);
    void (*choose)(void *data, int i);
    void *data;
};
/* In a function for a click or a key: use the list until something is chosen,
 * or nothing. r is on the screen, and what is chosen now is there with its name
 * 8 dots from the left. */
void choose_from(const struct choices *c, const struct rect *r);
/* Choose another folder than this one, with that list. In where.c. */
void choose_folder(char *folder, const struct rect *r);

/* ---- work that takes long ------------------------------------------------ */

/*
 * Call work_goes_on again and again between the other two. If the work goes on
 * for more than a second, a dialog says what it is and how far, and has a
 * button to stop it. Everything else goes on then, but can't be used. So in
 * work_goes_on things may change as they do in tick and console. Once it is
 * there, work_ends keeps the dialog for at least half a second.
 *
 * The icon is one from art.h. `all` is how much there is to do, or 0 if nobody
 * knows. If work_begins comes again before the end, that is the next part of
 * the same work. work_ends returns 1 if it was stopped, perhaps when it was
 * done already.
 */
void work_begins(int icon, const char *text, int all);
int work_ends(void);
/* This file or folder is next, or a piece of it (its path, but only the name is
 * shown), and it is so much of the work. Less than 0 takes something back.
 * Returns 0 if the user has stopped the work: then it mustn't be done any
 * more. */
int work_goes_on(const char *path, int part);
/* For a while it does something else, which perhaps can't be stopped. */
void work_says(const char *text, int can_stop);

/* A round button with its name. The first one has a ring outside of r. */
#define BUTTON_HEIGHT 20
#define BUTTON_RADIUS 6
void draw_button(const struct rect *r, const char *name, int first);

/* ---- a line to type in -------------------------------------------------- */

#define FIELD_SIZE 2048         /* as long as an address can be */
struct field {
    int font;
    struct rect r;              /* where its text is, in the window */
    int in_header;              /* or there, for field_click */
    char text[FIELD_SIZE];
    int size;                   /* at most, with the NUL */
    int from, to;               /* what is selected; the caret is at to */
    int hidden;                 /* so many dots are out at the left */
    int stays;                  /* the caret, while a dialog is in front */
};

/* All of its text is selected. */
void field_init(struct field *f, int font, const struct rect *r,
                const char *text, int size);
/* Without a frame, and with its caret only in the active window, unless it
 * stays. */
void field_draw(const struct window *w, const struct field *f);
void field_click(struct window *w, struct field *f, int x, int clicks,
                 int mods);
/* 1 if it was a key for the field. */
int field_key(struct field *f, int key, const struct event *e);
/* Cut, Copy, Paste and Select All: for the functions can and command of a
 * window while it has a field. */
int field_can(const struct field *f, int command);
/* Put this in the place of what is selected, if there is room. */
void field_put(struct field *f, const char *text);
void field_command(struct field *f, int command);

/* Is a caret shown in this half of the second? Only the active window has
 * one, and redraws it in tick. caret_now shows it at once, for example after
 * a key. */
extern int caret;
void caret_now(void);

/* ---- what all of them share --------------------------------------------- */

/* Cut and Copy put text here, for Paste. set_clipboard returns 0 if there
 * wasn't enough memory: then nothing should be cut. */
extern char *clipboard;                 /* null if there is none */
extern int clipboard_size;
extern unsigned clipboard_number;       /* another one after each copy */
int set_clipboard(const char *text, int n);
/* Or a picture, whose memory it takes over: there is only what was copied
 * last. */
extern struct bitmap clipped;           /* words is null if there is none */
void clip_picture(const struct bitmap *b);

/* The time, the disk and so on, not older than half a second. */
extern struct machine machine;

/* A date is shown as "29 Dec 2026". */
extern const char *const month_names[12];
/* How a size is shown: "24 KB", "3.1 MB". */
void size_text(char text[24], unsigned kib);
static inline unsigned in_kib(unsigned bytes)
{
    return bytes / 1024 + (bytes % 1024 != 0);
}

/* The next key or button, within so many ticks: 0 if there was none. Draws
 * what has changed before it waits, and keeps the clocks going. */
int wait_event(struct event *e, unsigned n);
/* Wait so long, with all events for later. Programs go on. */
void hold_on(unsigned n);
/* One turn of the loop: it lets the next event do its work. */
void next_turn(void);
void use_event(const struct event *e);  /* the second half of that */
void refresh(void);                     /* draw at once what has changed */
int key_of(const struct event *e);      /* see KEY_UP and so on */

/* ---- what one application does for the others --------------------------- */

/* All paths here begin with a slash and are written like in the directories
 * themselves, although small and capital letters mean the same. None of these
 * functions fails: they tell the user what is wrong. */

/* The windows for files, in files.c. The tests have a desktop without it:
 * there these functions are missing, and their commands grey. */
#define PERHAPS __attribute__((weak))
/* Show the files in a directory. */
void open_directory(const char *path) PERHAPS;
/* The one in the window for files that is nearest to the front, or "/". It
 * is where something new belongs. */
const char *directory_in_front(void) PERHAPS;
/* That of the window after so many others, from the front on, or null. */
const char *window_folder(int i) PERHAPS;
/* Make a new folder there, for the user to type its name. */
void new_folder(void) PERHAPS;
/* Ask first. The directory needn't exist. */
#define TRASH "/Trash"
void empty_trash(void) PERHAPS;
/* Take back what was done with files last, in whatever window, or do that
 * again. */
int can_undo_files(int redo) PERHAPS;
void undo_files(int redo) PERHAPS;

/* Notes: a window for a new text, or for a new program in BASIC. */
void open_notes(void);
void open_basic(void);
/* Show a text in a window. If one has it already, that comes to the front. */
void open_document(const char *path);
/* The same for a program, which also runs. */
void run_document(const char *path);
/* The same for Paint. */
void open_paint(void);
void open_picture(const char *path);
/* A file or a directory with all that is in it has moved or has another name
 * now, or it is gone: then to is null. The open documents have to know. */
void path_changed(const char *from, const char *to);

/* The same for Sheet. */
void open_sheets(void);
void open_sheet(const char *path);

/* The same for Web, with its first page or a file, which is read again if it is
 * there already. */
void open_web(void);
void open_page(const char *path);
/* What was at `from` is at `to` now, for path_changed. */
void pages_follow(const char *from, const char *to);

/* How many files and connections Share may have open: a program can't have more
 * than 16. */
int share_files(void);

/* Terminal: bring its window to the front and type this command there, with
 * Enter, if the shell is waiting for one. */
void run_in_terminal(const char *command);
/* The program that has the shell waiting, or null. */
const char *running_in_terminal(void);

/* An icon in a square of 32 dots, and its name below, from y + 33 on, as long
 * as it isn't wider than this. */
#define ICON_NAME_WIDTH 78
void draw_icon(int icon, int x, int y, const char *name, int inverted);
/* The directory of the disk's or the bin's icon, if one is at that place on
 * the screen and no window over it: files can be dropped there. */
const char *path_on_ground(int x, int y);
/* Is there something in the bin? Its icon tells. */
void look_into_bin(void);
/* While something is held over it, that icon is inverted. Null: none is. */
void light_on_ground(const char *path);

/* ---- between the files of the desktop itself ---------------------------- */

#define MENU_HEIGHT 20

void redraw_screen(int x, int y, int w, int h);
/* All but the ground and dialogs, in the order in which they were opened. If
 * one is closed, those after it move up. */
extern int window_count;
struct window *window_in_menu(int place);
void next_window(void);                 /* if there are at least two */
/* In a square of 17 dots: up or down, or to the left or the right. */
void draw_arrow(int x, int y, int down, int sideways);
extern int menu_is_open;
void draw_menus(void);
void redraw_menu(void);                 /* if one is open */
void menus_follow(void);                /* another window is active now */
void use_menus(const struct event *e);  /* the button is down in their bar */
void menu_key(int letter);              /* with Ctrl */
void redraw_time(void);
int papers_changed(void);               /* is there anything to be saved? */
int programs_run(void);                 /* any in BASIC? */
void open_about(void);
void open_settings(void);
int kept_view(void);                    /* how windows for files look: the */
void keep_view(int view);               /* number of the item in View */
int first_start(void);                  /* of a new disk with the windows? Only
                                         * the first call says so */
extern int background;                  /* of the ground: one of patterns */

struct application {
    const char *name;
    void (*open)(void);
};
extern const struct application applications[];

#endif
