#include "../basic/basic.h"
#include "../basic/disk.h"
#include "bmp.h"
#include "paper.h"
#include "program.h"

/* The window in which a program in BASIC runs. The interpreter is in
 * user/basic; it draws, prints and asks through the functions here. */

#define STEPS     2000          /* at a time: this takes less than 1 ms */
#define SHOW      10            /* ticks: a picture that isn't complete yet is
                                 * shown after so many */
#define MEMORY    (1024 * 1024) /* for each program */
#define MARGIN    3             /* dots around the text in the picture */
#define KEEP      (128 * 1024)  /* bytes of pictures from files */
#define KEYS      32
#define LINE_MOST 250           /* letters for an INPUT */

/* A picture from a file, for as long as the program runs: a game draws it
 * again and again. */
struct drawing {
    struct drawing *next;
    struct bitmap dots;
    char name[];
};

struct program {
    struct window *w;
    struct program *next;
    struct window *note;        /* where its text is, or null if that window is
                                 * closed: then this was its file, or "" */
    char path[PATH_SIZE], name[256];
    char *text;                 /* what runs now, or did */
    int size;
    struct basic *basic;        /* null when it is over */
    int runs;                   /* so say the title and the menu */
    int wrong;                  /* the line of a mistake that Notes doesn't
                                 * show yet */

    /* The program draws into canvas.dots, and the window shows canvas.before.
     * So nobody sees a picture that is half done. */
    struct canvas canvas;
    unsigned began;             /* what isn't shown yet: at this time */
    int rows, cols, row, col;   /* of text, and where PRINT goes on. That can
                                 * be one behind the last: the next letter
                                 * finds its place then */

    struct drawing *drawings;
    int kept;                   /* bytes in them */

    int asks;                   /* an INPUT waits for this line */
    char line[4 * LINE_MOST];
    int length;
    int keys[KEYS], key_count;  /* pressed, but not asked for yet */
    int one_by_one;             /* it does ask for them */
    int clicked, held;          /* the button, in the picture */
};

static struct program *programs;
static struct program *sounding;        /* whose tone is to be heard */

/* ---- the picture -------------------------------------------------------- */

/* The window gets what has been drawn since the last time, and the size of the
 * picture. Not earlier, or it would become large and small again, and move,
 * whenever a program with a small one begins. */
static void show(struct program *p)
{
    const struct bitmap *b = &p->canvas.dots;
    struct rect r = p->canvas.changed;
    p->began = ticks();
    if (p->w->w != b->w || p->w->h != b->h)
        set_size(p->w, b->w, b->h);
    if (r.w > 0) {
        redraw_part(p->w, r.x, r.y, r.w, r.h);
        canvas_keep(&p->canvas);        /* `before` becomes the same */
    }
}

static void touch(struct program *p, int x, int y, int w, int h)
{
    struct rect r = { x, y, w, h };
    canvas_touch(&p->canvas, &r);
}

static void clear(void *data)
{
    struct program *p = data;
    struct bitmap *b = &p->canvas.dots;
    memset(b->words, 0, (size_t)(b->h * WORDS(b->w)) * sizeof(unsigned));
    touch(p, 0, 0, b->w, b->h);
    p->row = p->col = 0;
}

/* An empty picture of this size. If there isn't enough memory for it, the old
 * one stays. */
static const char *new_picture(void *data, int w, int h)
{
    struct program *p = data;
    struct canvas new;
    struct bitmap b;
    if (w != p->canvas.dots.w || h != p->canvas.dots.h) {
        new_bitmap(&b, w, h);
        if (!canvas_init(&new, &b))
            return "7 there isn't enough memory for this.";
        canvas_free(&p->canvas);
        p->canvas = new;
        p->cols = (w - 2 * MARGIN) / TERMINAL_WIDTH;
        p->rows = (h - 2 * MARGIN) / TERMINAL_HEIGHT;
        if (p->w)
            redraw(p->w);
    }
    clear(p);
    return 0;
}

/* Where the file with this name is: a whole path, or in the folder of the
 * program. 0 if that is too long. */
static int find_file(const struct program *p, const char *name,
                     char path[PATH_SIZE])
{
    char folder[PATH_SIZE];
    folder_around(folder, p->note ? ((struct paper *)p->note->data)->path
                                  : p->path);
    if (*name != '/')
        return join(path, folder, name);
    snprintf(path, PATH_SIZE, "%s", name);
    return strlen(name) < PATH_SIZE;
}

static const char *open_bitmap(const struct program *p, const char *name,
                               struct bitmap *b)
{
    static char path[PATH_SIZE], wrong[PATH_SIZE + 80];
    char folder[PATH_SIZE];
    const char *problem = "can't be read.";
    int fd = -1, fits = find_file(p, name, path), exact;
    if (fits)
        fd = open(path, O_TRY);
    if (fd >= 0) {
        problem = bmp_read(fd, b, &exact);
        close(fd);
    }
    forget();                   /* the program says what is wrong */
    if (!problem)
        return 0;
    /* It may also be its folder that isn't there. */
    folder_around(folder, fits ? path : "/");
    if (fd == E_MISSING || (fd < 0 && !folder_exists(folder)))
        snprintf(wrong, sizeof(wrong), "53 there is no file %s.", name);
    else
        snprintf(wrong, sizeof(wrong), "71 %s %s", name, problem);
    return wrong;
}

/* Returns 0 if it can't be kept. */
static int keep(struct program *p, const char *name, const struct bitmap *b)
{
    int size = b->h * WORDS(b->w) * (int)sizeof(unsigned);
    struct drawing *d = 0;
    if (p->kept + size <= KEEP)
        d = malloc(sizeof(*d) + strlen(name) + 1);
    if (!d)
        return 0;
    memcpy(d->name, name, strlen(name) + 1);
    d->dots = *b;
    d->next = p->drawings;
    p->drawings = d;
    p->kept += size;
    return 1;
}

static void forget_drawings(struct program *p)
{
    while (p->drawings) {
        struct drawing *d = p->drawings;
        p->drawings = d->next;
        free(d->dots.words);
        free(d);
    }
    p->kept = 0;
}

static const char *draw_file(struct program *p, const struct basic_shape *s)
{
    const struct drawing *d = p->drawings;
    struct bitmap b;
    while (d && strcmp(d->name, s->text) != 0)
        d = d->next;
    const char *wrong = d ? 0 : open_bitmap(p, s->text, &b);
    if (wrong)
        return wrong;
    if (d)
        b = d->dots;
    draw_into(&p->canvas.dots);
    draw_dots(&b, s->x, s->y, s->color ? BLACK : WHITE);
    touch(p, s->x, s->y, b.w, b.h);
    if (!d && !keep(p, s->text, &b))
        free(b.words);
    return 0;
}

static void draw_words(struct program *p, const struct basic_shape *s)
{
    int font = s->large ? SYSTEM : SMALL, color = s->color ? BLACK : WHITE;
    int end = draw_bytes(font, s->x, s->y, s->text, s->n, color);
    touch(p, s->x, s->y, end - s->x, line_height(font));
}

static const char *draw_shape(void *data, const struct basic_shape *s)
{
    struct program *p = data;
    struct pen pen = { s->pen, 0, PATTERN + s->color };
    const char *wrong = 0;
    int half = s->pen / 2;
    draw_into(&p->canvas.dots);
    switch (s->kind) {
    case BASIC_LINE:
        draw_stroke(s->x, s->y, s->x2, s->y2, &pen);
        touch(p, min(s->x, s->x2) - half, min(s->y, s->y2) - half,
              max(s->x, s->x2) - min(s->x, s->x2) + s->pen,
              max(s->y, s->y2) - min(s->y, s->y2) + s->pen);
        break;
    case BASIC_BOX:
        draw_box(s->x, s->y, s->w, s->h, s->pen, pen.color);
        break;
    case BASIC_FILLBOX:
        fill(s->x, s->y, s->w, s->h, pen.color);
        break;
    case BASIC_OVAL:
        draw_oval(s->x, s->y, s->w, s->h, s->pen, pen.color);
        break;
    case BASIC_FILLOVAL:
        fill_oval(s->x, s->y, s->w, s->h, pen.color);
        break;
    case BASIC_PAINT:
        if (!canvas_fill(&p->canvas, s->x, s->y, patterns[s->color]))
            wrong = "7 there isn't enough memory for this.";
        break;
    case BASIC_TEXT:
        draw_words(p, s);
        break;
    case BASIC_PICTURE:
        wrong = draw_file(p, s);
        break;
    }
    if (s->w)
        touch(p, s->x, s->y, s->w, s->h);
    draw_into(0);
    return wrong;
}

static int point(void *data, int x, int y)
{
    return dot(&((struct program *)data)->canvas.dots, x, y);
}

/* ---- text in the picture ------------------------------------------------ */

static int text_x(int col)
{
    return MARGIN + col * TERMINAL_WIDTH;
}

static int text_y(int row)
{
    return MARGIN + row * TERMINAL_HEIGHT;
}

/* If the next line would be below the last one, all of the picture moves up,
 * with what is drawn in it. */
static void make_room(struct program *p)
{
    struct bitmap *b = &p->canvas.dots;
    int n = WORDS(b->w), up = TERMINAL_HEIGHT * n, all = b->h * n;
    if (p->row < p->rows)
        return;
    memmove(b->words, b->words + up, (size_t)(all - up) * sizeof(unsigned));
    memset(b->words + all - up, 0, (size_t)up * sizeof(unsigned));
    /* Or the feet of the line that is gone would still be seen. */
    memset(b->words, 0, (size_t)(MARGIN * n) * sizeof(unsigned));
    touch(p, 0, 0, b->w, b->h);
    p->row = p->rows - 1;
}

static void new_line(struct program *p)
{
    make_room(p);
    p->row++;
    p->col = 0;
}

static int is_control(char c)
{
    return (unsigned char)c < ' ' || c == 0x7F;
}

/* How many new rows this text needs, or `most` of them, and where the last one
 * begins in it. */
static int rows_for(const struct program *p, const char *s, int n, int most,
                    int *last)
{
    int rows = 0, col = p->col;
    for (int i = 0; i < n && rows < most; i++) {
        int letter = !is_control(s[i]) && (s[i] & 0xC0) != 0x80;
        if (s[i] == '\n' || (letter && col == p->cols)) {
            rows++;
            col = 0;
            *last = i + !letter;
        }
        col += letter;
    }
    return rows;
}

/* The letters are black on white, whatever was drawn there. */
static void print(void *data, const char *s, int n)
{
    struct program *p = data;
    /* If a text is so long that nothing of the picture stays, only the last
     * rows have to be drawn. */
    int last = 0, rows = rows_for(p, s, n, n, &last);
    if (rows > 2 * p->rows) {
        rows_for(p, s, n, rows - p->rows, &last);
        clear(p);
        p->row = p->rows;
        s += last;
        n -= last;
    }

    draw_into(&p->canvas.dots);
    while (n > 0) {
        int some = 0;
        /* Up to 4 bytes for a letter: there are more than fit into a line. */
        while (some < min(n, 4 * p->cols) && !is_control(s[some]))
            some++;
        if (!some) {
            if (*s == '\n')
                new_line(p);
            some = 1;
        } else {
            if (p->col >= p->cols)
                new_line(p);
            make_room(p);
            int x = text_x(p->col), y = text_y(p->row);
            some = bytes_that_fit(TERMINAL, s, some,
                                  text_x(p->cols) - x);
            int width = bytes_width(TERMINAL, s, some);
            fill(x, y, width, TERMINAL_HEIGHT, WHITE);
            draw_bytes(TERMINAL, x, y, s, some, BLACK);
            touch(p, x, y, width, TERMINAL_HEIGHT);
            p->col += width / TERMINAL_WIDTH;
        }
        s += some;
        n -= some;
    }
    draw_into(0);
}

static void locate(void *data, int row, int column)
{
    struct program *p = data;
    p->row = min(row, p->rows) - 1;
    p->col = min(column, p->cols) - 1;
}

static int cols(void *data)
{
    return ((struct program *)data)->cols;
}

/* White on black from edge to edge, so that nobody takes it for something that
 * the program has printed. */
static void print_mistake(struct program *p, const char *s)
{
    int width = p->canvas.dots.w;
    if (p->col)
        new_line(p);
    while (*s) {
        int n = bytes_in_line(TERMINAL, s, (int)strlen(s),
                              p->cols * TERMINAL_WIDTH);
        make_room(p);
        int y = text_y(p->row++);
        draw_into(&p->canvas.dots);
        fill(0, y, width, TERMINAL_HEIGHT, BLACK);
        draw_bytes(TERMINAL, text_x(0), y, s, n, WHITE);
        draw_into(0);
        touch(p, 0, y, width, TERMINAL_HEIGHT);
        s += n;
        if (*s == ' ')
            s++;
    }
}

/* ---- a line for INPUT --------------------------------------------------- */

/* The caret needs a place, too. */
static void place_caret(struct program *p)
{
    if (p->col >= p->cols)
        new_line(p);
    make_room(p);
}

static void type_letter(struct program *p, int c)
{
    char text[4];
    int n = utf8_put((uint32_t)c, text);
    /* It always fits into the picture without its first line. */
    int most = min(p->cols * (p->rows - 1), LINE_MOST);
    if (bytes_width(TERMINAL, p->line, p->length) / TERMINAL_WIDTH >= most)
        return;
    memcpy(p->line + p->length, text, (size_t)n);
    p->length += n;
    print(p, text, n);
}

static void take_letter_back(struct program *p)
{
    if (!p->length)
        return;
    do
        p->length--;
    while (p->length && (p->line[p->length] & 0xC0) == 0x80);
    if (!p->col) {
        p->col = p->cols;
        p->row--;
    }
    p->col--;
    draw_into(&p->canvas.dots);
    fill(text_x(p->col), text_y(p->row), TERMINAL_WIDTH, TERMINAL_HEIGHT,
         WHITE);
    draw_into(0);
    touch(p, text_x(p->col), text_y(p->row), TERMINAL_WIDTH, TERMINAL_HEIGHT);
}

static void redraw_caret(struct program *p)
{
    if (p->asks)
        redraw_part(p->w, text_x(p->col) - 1, text_y(p->row), 1,
                    TERMINAL_HEIGHT);
}

static void edit_line(struct program *p, int key)
{
    redraw_caret(p);
    if (key == '\n') {
        p->asks = 0;
        p->began = ticks();
        print(p, "\n", 1);
        basic_answer(p->basic, p->line, p->length);
    } else {
        if (key == '\b')
            take_letter_back(p);
        else if (key >= ' ' && key < KEY_UP)
            type_letter(p, key);
        place_caret(p);
        caret_now();
        show(p);
        redraw_caret(p);
    }
}

/* What was typed too early belongs to the line, but not if the program takes
 * the keys one by one: those were for something else. */
static void begin_line(struct program *p)
{
    int n = p->one_by_one ? 0 : p->key_count, used = 0;
    p->asks = 1;
    p->length = p->key_count = p->one_by_one = 0;
    place_caret(p);
    while (used < n && p->asks)
        edit_line(p, p->keys[used++]);
    p->key_count = n - used;
    memmove(p->keys, p->keys + used, (size_t)p->key_count * sizeof(int));
}

/* ---- keys, the mouse, time and sound ------------------------------------ */

static int next_key(void *data)
{
    struct program *p = data;
    int first = p->keys[0];
    p->one_by_one = 1;
    if (!p->key_count)
        return 0;
    memmove(p->keys, p->keys + 1, (size_t)--p->key_count * sizeof(int));
    return first;
}

/* If it is outside of the picture, it counts as being at the edge. */
static int mouse(void *data, int what)
{
    struct program *p = data;
    int x, y, down = mouse_in(p->w, &x, &y) && p->held;
    if (what == BASIC_X)
        return limit(x, 0, p->canvas.dots.w - 1);
    if (what == BASIC_Y)
        return limit(y, 0, p->canvas.dots.h - 1);
    down |= p->clicked;
    p->clicked = 0;
    return down;
}

static unsigned get_ticks(void *data)
{
    (void)data;
    return ticks();
}

static void now(void *data, struct basic_time *t)
{
    struct machine m;
    (void)data;
    if (machine_info(&m) == 0)
        *t = (struct basic_time){ m.year, m.month, m.day, m.hour, m.minute,
                                  m.second };
}

/* There is one speaker. Whoever began the last tone can end it. */
static void sound(void *data, unsigned hz)
{
    if (hz || sounding == data) {
        tone(hz);
        sounding = hz ? data : 0;
    }
}

/* ---- files -------------------------------------------------------------- */

static char file_path[PATH_SIZE];       /* what these are about */

/* With the reason, in the words of the desktop. For a full disk, which is 61,
 * it is there already. */
static const char *explain(const char *wrong)
{
    static char text[300];
    const char *reason = kernel_says();
    if (!wrong || !*wrong || !*reason || starts(wrong, "61 "))
        return wrong;
    snprintf(text, sizeof(text), "%s %s", wrong, reason);
    return text;
}

static int exists(void *data, const char *name)
{
    int found = find_file(data, name, file_path) && disk_exists(file_path);
    forget();
    return found;
}

static const char *read_file(void *data, const char *name, struct basic *b)
{
    return find_file(data, name, file_path) ?
           explain(disk_read(file_path, name, b)) : "";
}

static const char *about(const char *before, const char *path,
                         const char *after)
{
    static char text[120];
    char name[BASIC_NAME];
    snprintf(text, sizeof(text), "%s%s%s", before,
             basic_name(name, name_of(path)), after);
    return text;
}

/* Why there can't be a file with this path, if the kernel's words for it don't
 * help much. */
static const char *no_place(const char *path)
{
    char folder[PATH_SIZE];
    const char *name = name_of(path);
    folder_around(folder, path);
    if (!is_name(name) || (*name && name[strlen(name) - 1] == ' '))
        return "64 a name can't contain \" * : < > ? \\ | or end with a dot or "
               "a space.";
    if (is_for_trash(path))
        return about("70 only the trash can be called ", path, ".");
    if (folder_exists(path) > 0)
        return about("70 there is a folder ", *name ? path : folder,
                     " already.");
    if (folder_exists(folder) == 0)
        return about("76 there is no folder ", folder, ".");
    forget();
    return 0;
}

static const char *write_file(void *data, const char *name, const char *bytes,
                              int n, int add)
{
    const char *wrong;
    if (!find_file(data, name, file_path))
        return "64 the name of this file is too long.";
    wrong = bytes ? 0 : no_place(file_path);
    return wrong ? wrong :
           explain(disk_write(file_path, name, bytes, n, add));
}

static const char *remove_file(void *data, const char *name)
{
    return find_file(data, name, file_path) ?
           explain(disk_remove(file_path, name)) : "";
}

/* ---- running ------------------------------------------------------------ */

/* The title says how it stands, and in the menu of this window is Stop or Run.
 * As long as a menu is open, that stays what somebody is going to click on. */
static void tell(struct program *p)
{
    char title[sizeof(p->w->title)];
    if (p->basic || !menu_is_open)
        p->runs = p->basic != 0;
    snprintf(title, sizeof(title), "%s%s", p->name,
             p->runs ? "" : " – ended");
    if (strcmp(title, p->w->title) != 0)
        set_title(p->w, title);
}

/* Select the line with the mistake, if the text is still the same. But not
 * while somebody is working there, or in a dialog that may belong to it: what
 * is typed next would replace the line. */
static void show_line(struct program *p)
{
    int size;
    if (!p->wrong || !p->note || p->note == active ||
        active->kind->flags & DIALOG)
        return;
    const char *now = note_text(p->note, &size);
    if (size == p->size && memcmp(now, p->text, (size_t)size) == 0)
        note_select_line(p->note, p->wrong);
    p->wrong = 0;
}

static void end(struct program *p)
{
    basic_free(p->basic);
    p->basic = 0;
    forget_drawings(p);
    redraw_caret(p);
    p->asks = 0;
    show(p);
    tell(p);
}

static void end_with_mistake(struct program *p)
{
    p->wrong = basic_line(p->basic);
    print_mistake(p, basic_mistake(p->basic));
    show_line(p);
    end(p);
}

static unsigned run(struct window *w)
{
    struct program *p = w->data;
    int x, y, state, left;
    if (!mouse_in(w, &x, &y))
        p->held = 0;
    show_line(p);
    if (!p->basic && p->runs)           /* a menu was open when it ended */
        tell(p);
    if (!p->basic || p->asks)
        return FOREVER;
    if (basic_pauses(p->basic))         /* the next picture begins now */
        p->began = ticks();
    state = basic_run(p->basic, STEPS);
    if (basic_pauses(p->basic) || ticks() - p->began >= SHOW)
        show(p);
    switch (state) {
    case BASIC_RUNS:
        return 0;
    case BASIC_WAITS:
        left = (int)(basic_wake(p->basic) - ticks());
        if (!basic_pauses(p->basic))    /* there may be something to show */
            left = min(left, SHOW);
        return left > 0 ? (unsigned)left : 0;
    case BASIC_ASKS:
        begin_line(p);
        show(p);
        return p->asks ? FOREVER : 0;
    case BASIC_MISTAKE:
        end_with_mistake(p);
        return FOREVER;
    }
    end(p);
    return FOREVER;
}

static struct basic *compile(struct program *p)
{
    struct basic_host host = {
        .data = p, .memory = MEMORY, .print = print, .cls = clear,
        .locate = locate, .cols = cols, .ticks = get_ticks, .now = now,
        .key = next_key, .tone = sound, .exists = exists, .read = read_file,
        .write = write_file, .remove = remove_file, .window = new_picture,
        .draw = draw_shape, .point = point, .mouse = mouse,
    };
    return basic_new(&host, p->text, p->size);
}

/* That of its text, without the ending. */
static void take_name(struct program *p, const char *name)
{
    snprintf(p->name, sizeof(p->name), "%s", name);
    p->name[strlen(p->name) - strlen(ending_of(p->name))] = '\0';
}

/* Take the text as it is in Notes now, if that is still open. 0 if there isn't
 * enough memory. */
static int get_text(struct program *p)
{
    int size;
    if (!p->note)
        return 1;
    const char *text = note_text(p->note, &size);
    char *copy = malloc((size_t)size + 1);
    if (!copy)
        return 0;
    memcpy(copy, text, (size_t)size);
    copy[size] = '\0';
    free(p->text);
    p->text = copy;
    p->size = size;
    take_name(p, ((struct paper *)p->note->data)->name);
    return 1;
}

/* "something is missing: BOX x, y, w, h": what is behind the last colon gets a
 * row of its own, so that it isn't broken in the middle. The first colon is
 * that of the line's number. */
static void break_at_form(char *text)
{
    char *last = 0;
    int colons = 0;
    for (char *s = text; *s; s++) {
        if (s[0] == ':' && s[1] == ' ') {
            last = s;
            colons++;
        }
    }
    if (colons > 1)
        last[1] = '\n';
}

int programs_run(void)
{
    for (struct program *p = programs; p; p = p->next)
        if (p->basic)
            return 1;
    return 0;
}

/* From the beginning. Returns 0 if that isn't possible, and has said why. */
static int start(struct program *p)
{
    static const char no_memory[] = "There isn't enough memory for this.";
    p->wrong = 0;
    if (!get_text(p) || !(p->basic = compile(p))) {
        ask(CAUTION, no_memory, "OK");
        return 0;
    }
    if (basic_run(p->basic, 0) == BASIC_MISTAKE) {
        int line = basic_line(p->basic);
        char text[300];
        snprintf(text, sizeof(text), "%s", basic_mistake(p->basic));
        break_at_form(text);
        basic_free(p->basic);
        p->basic = 0;
        if (p->note && line) {
            activate(p->note);
            keep_in_sight = note_select_line(p->note, line);
        }
        ask(CAUTION, text, "OK");
        keep_in_sight.h = 0;
        return 0;
    }
    if (new_picture(p, BASIC_W, BASIC_H)) {
        basic_free(p->basic);
        p->basic = 0;
        ask(CAUTION, no_memory, "OK");
        return 0;
    }
    p->key_count = p->one_by_one = p->clicked = p->held = 0;
    p->began = ticks();
    return 1;
}

/* ---- the window --------------------------------------------------------- */

static void draw(struct window *w)
{
    const struct program *p = w->data;
    draw_bitmap(&p->canvas.before, 0, 0);
    if (p->asks && caret && w == active)
        fill(text_x(p->col) - 1, text_y(p->row), 1, TERMINAL_HEIGHT, BLACK);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct program *p = w->data;
    (void)x;
    (void)y;
    (void)clicks;
    (void)mods;
    p->clicked = p->held = 1;
}

static void key(struct window *w, int key, const struct event *e)
{
    struct program *p = w->data;
    (void)e;
    if (p->asks)
        edit_line(p, key);
    else if (p->basic && p->key_count < KEYS)
        p->keys[p->key_count++] = key;
}

static void tick(struct window *w)
{
    if (w == active)
        redraw_caret(w->data);
}

static int can(struct window *w, int command)
{
    const struct program *p = w->data;
    return command == DO_NEW || command == DO_COPY ||
           command == (p->runs ? DO_STOP : DO_RUN);
}

static void copy(const struct program *p)
{
    const struct bitmap *b = &p->canvas.before;
    struct bitmap new;
    if (!new_bitmap(&new, b->w, b->h)) {
        ask(CAUTION, "There isn't enough memory for the clipboard.", "OK");
        return;
    }
    memcpy(new.words, b->words,
           (size_t)(b->h * WORDS(b->w)) * sizeof(unsigned));
    clip_picture(&new);
}

static void command(struct window *w, int command)
{
    struct program *p = w->data;
    if (command == DO_NEW)
        open_basic();
    else if (command == DO_COPY)
        copy(p);
    else if (command == DO_STOP)
        end(p);
    else if (start(p))
        tell(p);
}

static void free_program(struct program *p)
{
    basic_free(p->basic);
    forget_drawings(p);
    canvas_free(&p->canvas);
    free(p->text);
    free(p);
}

static void closed(struct window *w)
{
    struct program **p = &programs;
    while (*p != w->data)
        p = &(*p)->next;
    *p = (*p)->next;
    free_program(w->data);
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key, .tick = tick, .run = run,
    .close = closed, .can = can, .command = command,
};

/* ---- for Notes ---------------------------------------------------------- */

static struct program *program_of(const struct window *note)
{
    struct program *p = programs;
    while (p && p->note != note)
        p = p->next;
    return p;
}

void run_program(struct window *note)
{
    struct program *p = program_of(note);
    if (p) {
        end(p);
        if (start(p)) {
            tell(p);
            activate(p->w);
        }
        return;
    }
    p = malloc(sizeof(*p));
    if (!p) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(p, 0, sizeof(*p));
    p->note = note;
    p->runs = 1;
    if (!start(p) || !(p->w = open_window(&kind, p->name, BASIC_W, BASIC_H,
                                          p))) {
        free_program(p);
        return;
    }
    p->w->new_item = "New Program";
    p->next = programs;
    programs = p;
}

void program_has_note(struct window *note)
{
    const struct paper *paper = note->data;
    struct program *p = program_of(note);
    if (!p) {
        p = programs;
        while (p && (p->note || !*p->path || !same_path(p->path, paper->path)))
            p = p->next;
    }
    if (p) {
        p->note = note;
        take_name(p, paper->name);
        tell(p);
    }
}

void program_loses_note(struct window *note)
{
    struct program *p = program_of(note);
    if (p) {
        snprintf(p->path, sizeof(p->path), "%s",
                 ((struct paper *)note->data)->path);
        p->note = 0;
    }
}

void programs_follow(const char *from, const char *to)
{
    for (struct program *p = programs; p; p = p->next) {
        if (!p->note && follow(p->path, from, to)) {
            take_name(p, name_of(p->path));
            tell(p);
        }
    }
}
