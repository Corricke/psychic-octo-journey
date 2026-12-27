#include "lib.h"

/*
 * edit <file>: a full-screen text editor for the 80x25 screen and for
 * serial terminals.
 *
 * The text is one buffer with a gap at the place of the last edit, so
 * typing never moves more than the text between two edits. Lines are not
 * indexed: they are found by looking for newlines around the cursor.
 *
 * The screen is composed in memory after each batch of keys and compared
 * with what is already there, and only the difference is sent. Everything
 * is drawn with absolute positions, which also works in a terminal window
 * that is larger than 80x25.
 */

#define CTRL(c) ((c) & 0x1F)

#define COLS      79            /* writing the 80th would wrap */
#define TEXT_ROWS 23
#define STATUS    23
#define HELP      24
#define ROWS      25

#define SAVE_MAX  (1024 * 1024) /* the kernel's limit for a written file */
#define PATH_SIZE 81            /* and for a path, with the NUL */
#define TAB       8

/* ---- the text ---------------------------------------------------------- */

#define GROW 65536

static char *buf;
static int cap;                 /* allocated */
static int size;                /* bytes of text; the gap is the rest */
static int gap;                 /* offset of the gap */

static int cur;                 /* the cursor, an offset into the text */
static int line_no;             /* its line, counted from 0 */
static int goal = -1;           /* column to keep in vertical moves */
static int top;                 /* start of the first line on the screen */
static int left;                /* first column on the screen */

static char name[PATH_SIZE];
static int on_disk;             /* name is the file that we read or wrote */
static int modified;
static char message[COLS + 1];  /* shown until the next key */

static char *add(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    *p = '\0';
    return p;
}

static char *add_num(char *p, int v)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        *p++ = tmp[--n];
    *p = '\0';
    return p;
}

static void say(const char *s)
{
    add(message, s);
}

static unsigned char at(int pos)
{
    return (unsigned char)buf[pos < gap ? pos : pos + cap - size];
}

/* Make the gap at least n bytes wide. */
static int reserve(int n)
{
    if (cap - size >= n)
        return 0;
    int want = size + n + GROW, tail = size - gap;
    char *bigger = realloc(buf, (size_t)want);
    if (!bigger) {
        say("Out of memory, nothing changed");
        return -1;
    }
    memmove(bigger + want - tail, bigger + cap - tail, (size_t)tail);
    buf = bigger;
    cap = want;
    return 0;
}

static void move_gap(int pos)
{
    int len = cap - size;
    if (pos < gap)
        memmove(buf + pos + len, buf + pos, (size_t)(gap - pos));
    else
        memmove(buf + gap, buf + gap + len, (size_t)(pos - gap));
    gap = pos;
}

static int line_start(int pos)
{
    while (pos > 0 && at(pos - 1) != '\n')
        pos--;
    return pos;
}

/* Where the next line starts, -1 if this is the last one. */
static int next_line(int pos)
{
    while (pos < size)
        if (at(pos++) == '\n')
            return pos;
    return -1;
}

/* CR LF counts as one character, which the cursor never gets into. */
static int is_crlf(int pos)
{
    return pos >= 0 && pos + 1 < size && at(pos) == '\r' && at(pos + 1) == '\n';
}

static int line_end(int pos)
{
    while (pos < size && at(pos) != '\n' && !is_crlf(pos))
        pos++;
    return pos;
}

static int next_char(int pos)
{
    return pos == size ? pos : pos + (is_crlf(pos) ? 2 : 1);
}

static int prev_char(int pos)
{
    return pos == 0 ? pos : pos - (is_crlf(pos - 2) ? 2 : 1);
}

static int advance(int col, int c)
{
    return c == '\t' ? (col / TAB + 1) * TAB : col + 1;
}

static int column(int pos)
{
    int col = 0;
    for (int p = line_start(pos); p < pos; p++)
        col = advance(col, at(p));
    return col;
}

/* The place in a line that is closest to a column, from the left. */
static int at_column(int line, int col)
{
    int end = line_end(line), c = 0;
    while (line < end && (c = advance(c, at(line))) <= col)
        line++;
    return line;
}

/* ---- editing, always at the cursor -------------------------------------- */

static void go_to(int pos)
{
    for (int p = cur; p < pos; p++)
        line_no += at(p) == '\n';
    for (int p = pos; p < cur; p++)
        line_no -= at(p) == '\n';
    cur = pos;
}

/* Get ready to change the text at the cursor. */
static void touch(void)
{
    if (top > cur)              /* keep it at the start of a line */
        top = line_start(cur);
    move_gap(cur);
    modified = 1;
}

static void insert(const char *s, int n)
{
    if (reserve(n) < 0)
        return;
    touch();
    memcpy(buf + gap, s, (size_t)n);
    gap += n;
    size += n;
    go_to(cur + n);
    if (is_crlf(cur - 1))       /* a stray CR got an LF behind it */
        go_to(cur - 1);
}

static void erase(int n)
{
    if (n == 0)
        return;
    touch();
    size -= n;                  /* the gap swallows them */
    if (is_crlf(cur - 1))
        go_to(cur - 1);
}

/* Enter ends the line the way the rest of the file does. */
static void split_line(void)
{
    int end = line_end(cur), line = line_start(cur);
    int crlf = end < size ? at(end) == '\r' : line > 0 && is_crlf(line - 2);
    if (crlf)
        insert("\r\n", 2);
    else
        insert("\n", 1);
}

/* Up or down by lines, taking the view along or not. */
static void move_lines(int n, int scroll)
{
    int line = line_start(cur);
    if (goal < 0)
        goal = column(cur);

    for (; n > 0; n--) {
        int next = next_line(line);
        if (next < 0)
            break;
        line = next;
        /* Stop scrolling when the end of the text is in sight. */
        int below = scroll ? top : -1;
        for (int i = 0; i < TEXT_ROWS && below >= 0; i++)
            below = next_line(below);
        if (below >= 0)
            top = next_line(top);
    }
    for (; n < 0 && line > 0; n++) {
        line = line_start(line - 1);
        if (scroll && top > 0)
            top = line_start(top - 1);
    }
    go_to(at_column(line, goal));
}

static char *cut;               /* what Ctrl-K took */
static int cut_len, cut_cap;

static void cut_line(int more)  /* more: add to the lines already cut */
{
    int line = line_start(cur), end = next_line(cur);
    int n = (end < 0 ? size : end) - line, old = more ? cut_len : 0;

    if (n == 0)
        return;
    if (old + n > cut_cap) {
        int want = old + n + old / 2;
        char *bigger = realloc(cut, (size_t)want);
        if (!bigger) {
            say("Out of memory, nothing cut");
            return;
        }
        cut = bigger;
        cut_cap = want;
    }
    for (int i = 0; i < n; i++)
        cut[old + i] = (char)at(line + i);
    cut_len = old + n;
    go_to(line);
    erase(n);
}

/* The last line of a file may have been cut without a newline. It needs
 * one when it is put in front of other text. */
static void paste(void)
{
    int more = cur < size;
    if (cut_len == 0 || reserve(cut_len + 2) < 0)
        return;
    insert(cut, cut_len);
    if (more && cut[cut_len - 1] != '\n')
        split_line();
}

/* ---- the screen --------------------------------------------------------- */

#define REVERSE 0x100
#define BLANK   ' '

static unsigned short want[ROWS][COLS];     /* character and REVERSE */
static unsigned short shown[ROWS][COLS];
static int garbled = 1;         /* the screen is not what shown says */
static int scr_row, scr_col, scr_attr;      /* of the terminal's cursor */

static const char *prompt;      /* replaces the status line if set */
static const char *answer;

static char out[1024];
static int out_len;

/* The console even if the output is redirected. */
static void flush(void)
{
    write(2, out, out_len);
    out_len = 0;
}

static void send(const char *s)
{
    while (*s) {
        if (out_len == sizeof(out))
            flush();
        out[out_len++] = *s++;
    }
}

static void send_cell(int cell)
{
    char s[2] = { (char)cell, 0 };
    if ((cell & REVERSE) != scr_attr) {
        scr_attr = cell & REVERSE;
        send(scr_attr ? "\x1b[7m" : "\x1b[0m");
    }
    send(s);
    scr_col++;
}

static void move_to(int row, int col)
{
    char s[24], *p = add(s, "\x1b[");
    if (row == scr_row && col == scr_col)
        return;
    p = add_num(p, row + 1);
    p = add(p, ";");
    p = add_num(p, col + 1);
    add(p, "H");
    send(s);
    scr_row = row;
    scr_col = col;
}

static void clear_screen(void)
{
    send("\x1b[0m\x1b[2J\x1b[H");
    scr_row = scr_col = scr_attr = 0;
}

static void draw_row(int row)
{
    const unsigned short *w = want[row];
    unsigned short *s = shown[row];
    int end = COLS, stale = 0;

    while (end > 0 && w[end - 1] == BLANK)
        end--;
    for (int c = 0; c < end; c++) {
        if (w[c] == s[c])
            continue;
        /* Repeating a few characters is shorter than jumping over them. */
        if (row != scr_row || scr_col > c || c - scr_col > 6)
            move_to(row, c);
        while (scr_col <= c)
            send_cell(w[scr_col]);
        s[c] = w[c];
    }
    for (int c = end; c < COLS; c++) {
        stale |= s[c] != BLANK;
        s[c] = BLANK;
    }
    if (stale) {
        move_to(row, end);
        if (scr_attr)
            send("\x1b[0m");
        scr_attr = 0;
        send("\x1b[K");
    }
}

/* Terminals and the VGA disagree about bytes outside ASCII, and control
 * characters would be obeyed: these stand out as a reversed "?". */
static unsigned short visible(int c)
{
    return (unsigned short)(c >= ' ' && c < 0x7F ? c : '?' | REVERSE);
}

/* Put text on the status line; returns where it ends. */
static int put(int col, const char *s)
{
    for (; *s && col < COLS; s++)
        want[STATUS][col++] = visible((unsigned char)*s) ^ REVERSE;
    return col;
}

/* The same in limited room, leaving out the beginning if necessary. */
static int put_tail(int col, const char *s, int room)
{
    int len = (int)strlen(s);
    if (len <= room)
        return put(col, s);
    return put(put(col, "..."), s + len - (room > 3 ? room - 3 : 0));
}

/* Returns the cursor's column if it is in this line. */
static int compose_status(int col)
{
    char where[48];
    for (int c = 0; c < COLS; c++)
        want[STATUS][c] = BLANK | REVERSE;
    if (prompt) {
        int c = put(1, prompt);
        return answer ? put_tail(c, answer, COLS - 1 - c) : c;
    }

    add_num(add(add_num(add(where, "Line "), line_no + 1), "  Col "), col + 1);
    int right = COLS - 1 - (int)strlen(where);
    int room = right - 15 - (int)strlen(message);
    int c = put_tail(1, name, room < 12 ? 12 : room);
    if (modified)
        c = put(c, " [modified]");
    put(c + 2, message);
    want[STATUS][right - 1] = BLANK | REVERSE;
    put(right, where);
    return -1;
}

static void compose_line(int row, int pos)
{
    unsigned short *w = want[row];
    int end = line_end(pos), col = 0;

    if (left > 0 && pos < end)
        w[0] = '<' | REVERSE;
    for (; pos < end; pos++) {
        int c = at(pos), from = col - left;
        if (from >= COLS) {     /* there is more to the right */
            w[COLS - 1] = '>' | REVERSE;
            return;
        }
        if (c != '\t' && from >= (left > 0))
            w[from] = visible(c);
        col = advance(col, c);
    }
}

/* Number of lines between two offsets; doesn't count far beyond a page. */
static int lines_between(int from, int to)
{
    int n = 0;
    for (; from < to && n < 2 * TEXT_ROWS; from++)
        n += at(from) == '\n';
    return n;
}

/* Scroll so that the cursor is on the screen. */
static void follow_cursor(int col)
{
    int line = line_start(cur), above = -1;
    if (line < top) {
        above = lines_between(line, top) < TEXT_ROWS ? 0 : TEXT_ROWS / 2;
    } else {
        int row = lines_between(top, line);
        if (row >= TEXT_ROWS)
            above = row < 2 * TEXT_ROWS ? TEXT_ROWS - 1 : TEXT_ROWS / 2;
    }
    if (above >= 0)
        for (top = line; above > 0 && top > 0; above--)
            top = line_start(top - 1);

    /* The outer columns may hold a "<" or ">". Move half a screen at a
     * time, as every row has to be redrawn. */
    if (col < left + (left > 0) || col > left + COLS - 2)
        left = col < COLS - 1 ? 0 : col - COLS / 2;
}

static void refresh(void)
{
    int col = column(cur);
    follow_cursor(col);

    if (garbled)
        clear_screen();
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            want[r][c] = BLANK;
            if (garbled)
                shown[r][c] = BLANK;
        }
    garbled = 0;

    for (int r = 0, pos = top; r < TEXT_ROWS && pos >= 0; r++) {
        compose_line(r, pos);
        pos = next_line(pos);
    }
    int prompt_col = compose_status(col);
    const char *help = prompt
        ? (answer ? " Enter Accept  Esc Cancel  ^U Clear" : " Esc Cancel")
        : " ^S Save  ^O Save as  ^Q Quit  ^F Find  ^G Next  ^K Cut line"
          "  ^U Paste";
    for (int c = 0; help[c]; c++)
        want[HELP][c] = (unsigned char)help[c];

    for (int r = 0; r < ROWS; r++)
        draw_row(r);
    if (scr_attr)
        send("\x1b[0m");
    scr_attr = 0;
    if (prompt_col >= 0)
        move_to(STATUS, prompt_col < COLS ? prompt_col : COLS - 1);
    else
        move_to(lines_between(top, cur), col - left);
    flush();
}

/* ---- keys --------------------------------------------------------------- */

enum {
    KEY_UP = 256, KEY_DOWN, KEY_RIGHT, KEY_LEFT, KEY_HOME, KEY_END,
    KEY_DELETE, KEY_PGUP, KEY_PGDN, KEY_ESC,
    KEY_OTHER,                  /* one that we have no use for */
    KEY_NONE,                   /* no more input */
};

static int unread = -1;         /* a key for get_key to return once more */
static int late;                /* the last key was first taken for Esc */

/* One key, after bringing the screen up to date if we have to wait. */
static int get_key(void)
{
    static unsigned char in[256];
    static int in_len, in_pos;
    static int esc, param;      /* esc: 1 after ESC, 2 inside ESC [ ... */

    if (unread >= 0) {
        int key = unread;
        unread = -1;
        return key;
    }
    late = 0;
    for (;;) {
        if (in_pos == in_len) {
            refresh();
            unsigned before = ticks();
            in_pos = 0;
            in_len = read(0, in, sizeof(in));
            if (in_len <= 0) {
                in_len = 0;
                return KEY_NONE;
            }
            /* A sequence may be cut in two by read(), but its bytes come
             * at once: after a pause, the ESC was the Esc key. And a key
             * without a pause was typed before the message could be read,
             * maybe during a long save that failed. */
            if (ticks() - before > 10) {
                esc = 0;
                message[0] = '\0';
            }
        }

        int c = in[in_pos++];
        if (c == 27) {
            esc = 1;
            /* Probably the Esc key. If it is an arrow key after all, the
             * rest is still recognized, and comes back as a late key. */
            if (in_pos == in_len)
                return KEY_ESC;
        } else if (esc == 1) {
            esc = 0;
            if (c != '[' && c != 'O') {     /* terminals send ESC O for F1 */
                in_pos--;
                return KEY_ESC;
            }
            esc = 2;
            param = 0;
            late = in_pos == 1;
        } else if (esc == 2) {
            if (c >= '0' && c <= '9' && param < 100)
                param = param * 10 + c - '0';
            if (c < '@')
                continue;
            esc = 0;
            switch (c) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case 'H': return KEY_HOME;
            case 'F': return KEY_END;
            case '~':
                switch (param) {
                case 1: case 7: return KEY_HOME;
                case 4: case 8: return KEY_END;
                case 3: return KEY_DELETE;
                case 5: return KEY_PGUP;
                case 6: return KEY_PGDN;
                }
            }
            return KEY_OTHER;
        } else {
            return c;
        }
    }
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int is_text(int key)
{
    return key == '\t' || (key >= ' ' && key < 256 && key != 0x7F);
}

/* One key for a question on the status line, KEY_ESC to cancel it. The
 * question goes away at once for Esc, but is back if that was only the
 * beginning of another key. */
static int get_reply(const char *question, const char *typed)
{
    int key;
    do {
        prompt = question;
        answer = typed;
        key = get_key();
        prompt = answer = 0;
        if (key != KEY_ESC)
            return key == CTRL('c') || key == KEY_NONE ? KEY_ESC : key;
        key = get_key();
    } while (late);
    unread = key;
    return KEY_ESC;
}

/* Ask for a line of text, editing what is in s. Returns 0 if cancelled. */
static int ask(const char *question, char *s, int max)
{
    int len = (int)strlen(s), key;
    while ((key = get_reply(question, s)) != KEY_ESC) {
        if (key == '\r' || key == '\n')
            return 1;
        if ((key == '\b' || key == 0x7F) && len > 0)
            len--;
        else if (key == CTRL('u'))
            len = 0;
        else if (is_text(key) && len < max - 1)
            s[len++] = (char)key;
        s[len] = '\0';
    }
    return 0;
}

/* Returns 'y' or 'n', or KEY_ESC if cancelled. */
static int ask_yes_no(const char *question)
{
    int key;
    do
        key = lower(get_reply(question, 0));
    while (key != 'y' && key != 'n' && key != KEY_ESC);
    return key;
}

/* ---- commands ----------------------------------------------------------- */

/* Read the file. Returns -1 with a message if it can't be edited. */
static int load(void)
{
    const char *why = 0;
    int fd = open(name, O_RDONLY), n = 0;
    if (fd < 0) {
        say("New file");
        return 0;
    }
    on_disk = 1;
    do {
        size += n;
        gap = size;
        if (size > SAVE_MAX)    /* it could never be saved */
            why = "larger than 1 MiB";
        else if (reserve(4096) < 0)
            why = "not enough memory";
        else if ((n = read(fd, buf + gap, cap - size)) < 0)
            why = "read error";
    } while (!why && n > 0);
    close(fd);
    if (why)
        fdprintf(2, "edit: %s: %s\n", name, why);
    return why ? -1 : 0;
}

static int write_file(const char *path, int mode)
{
    int fd = open(path, mode);
    if (fd < 0) {
        say("NOT SAVED: can't write that file");
        return -1;
    }
    move_gap(size);             /* one write needs the least memory there */
    int written = write(fd, buf, size), closed = close(fd);
    if (written == size && closed == 0)
        return 0;
    say(written < size ? "NOT SAVED: out of memory"
                       : "NOT SAVED: disk or directory full");
    modified = 1;               /* what the file held before may be gone */
    return -1;
}

/* The kernel reports trouble right on the console. Let it do that at the
 * top, where it can't scroll; the caller has everything drawn again. */
static void get_ready_to_save(void)
{
    say("Saving...");           /* it can take a while */
    refresh();
    move_to(0, 0);
    flush();
}

/* Returns 0 if the text is safely on the disk. */
static int save(const char *path)
{
    int mode = O_WRONLY;

    if (size > SAVE_MAX) {
        say("NOT SAVED: larger than 1 MiB");
        return -1;
    }

    get_ready_to_save();

    if (!on_disk || strcmp(path, name) != 0) {
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            close(fd);
            int key = ask_yes_no("That file already exists. "
                                 "Overwrite it? (y/n) ");
            if (key == 'n')
                say("Not saved");
            if (key != 'y')
                return -1;
            get_ready_to_save();
        } else {
            /* Probably there is no such file, but it could also be too
             * big for the kernel to read. Appending makes a new file and
             * fails for that one, where O_WRONLY would destroy it. */
            mode = O_APPEND;
            garbled = 1;
        }
    }
    if (write_file(path, mode) < 0) {
        garbled = 1;
        return -1;
    }
    if (path != name)
        add(name, path);
    on_disk = 1;
    modified = 0;
    add(add_num(add(message, "Saved "), size), " bytes");
    return 0;
}

static void save_as(void)
{
    char path[PATH_SIZE];
    add(path, name);
    if (ask("Save as: ", path, sizeof(path)) && path[0])
        save(path);
}

/* Returns 1 if it is fine to leave. */
static int quit(void)
{
    if (!modified)
        return 1;
    int key = ask_yes_no("Save the changes before quitting? (y/n) ");
    return key == 'n' || (key == 'y' && save(name) == 0);
}

static char pattern[60];

static int matches(int pos)
{
    for (int i = 0; pattern[i]; i++)
        if (pos + i >= size ||
            lower(at(pos + i)) != lower((unsigned char)pattern[i]))
            return 0;
    return 1;
}

/* Go to the next match, continuing at the top after the end. */
static void find_next(void)
{
    int pos = cur;
    if (!pattern[0])
        return;
    do {
        pos = pos < size ? pos + 1 : 0;
        if (matches(pos)) {
            if (pos <= cur)
                say(pos == cur ? "No other match" : "Continued at the top");
            go_to(pos);
            return;
        }
    } while (pos != cur);
    say("Not found");
}

static void find(void)
{
    char question[COLS + 1], word[sizeof(pattern)] = "";
    char *p = add(question, "Find");
    if (pattern[0]) {           /* Enter alone looks for it again */
        p = add(p, " [");
        for (int i = 0; pattern[i] && i < 20; i++) {
            *p++ = pattern[i];
            *p = '\0';
        }
        p = add(p, strlen(pattern) > 20 ? "...]" : "]");
    }
    add(p, ": ");
    if (!ask(question, word, sizeof(word)))
        return;
    if (word[0])
        add(pattern, word);
    find_next();
}

/* Returns 1 when it is time to quit. */
static int edit(void)
{
    int last = 0;
    for (;;) {
        int key = get_key();
        if (key == KEY_ESC)     /* maybe only the first byte of a key */
            continue;
        if (key == CTRL('l')) { /* something else wrote on the screen */
            garbled = 1;
            continue;
        }
        if (key != KEY_UP && key != KEY_DOWN && key != KEY_PGUP &&
            key != KEY_PGDN)
            goal = -1;

        switch (key) {
        case KEY_UP:    move_lines(-1, 0); break;
        case KEY_DOWN:  move_lines(1, 0); break;
        case KEY_PGUP:  move_lines(-(TEXT_ROWS - 1), 1); break;
        case KEY_PGDN:  move_lines(TEXT_ROWS - 1, 1); break;
        case KEY_LEFT:  go_to(prev_char(cur)); break;
        case KEY_RIGHT: go_to(next_char(cur)); break;
        case KEY_HOME:  go_to(line_start(cur)); break;
        case KEY_END:   go_to(line_end(cur)); break;
        case '\r': case '\n':
            split_line();
            break;
        case '\b': case 0x7F: {
            int n = cur - prev_char(cur);
            go_to(cur - n);
            erase(n);
            break;
        }
        case KEY_DELETE:
            erase(next_char(cur) - cur);
            break;
        case CTRL('k'):
            cut_line(last == CTRL('k'));
            break;
        case CTRL('u'): paste(); break;
        case CTRL('s'): save(name); break;
        case CTRL('o'): save_as(); break;
        case CTRL('f'): find(); break;
        case CTRL('g'): find_next(); break;
        case CTRL('c'):
            say("^Q quits");
            break;
        case CTRL('q'):
            if (quit())
                return 0;
            break;
        case KEY_NONE:          /* the input was redirected */
            return modified ? -1 : 0;
        default:
            if (is_text(key)) {
                char c = (char)key;
                insert(&c, 1);
            }
        }
        last = key;
    }
}

int main(const char *args)
{
    const char *rest = next_word(args, name, sizeof(name));
    if (!rest || !name[0] || *rest) {
        fdprintf(2, "usage: edit <file>\n");
        return 1;
    }
    if (load() < 0)
        return 1;
    if (conmode(1) < 0) {
        fdprintf(2, "edit: can't run in the background\n");
        return 1;
    }

    int rc = edit();
    conmode(0);
    clear_screen();
    flush();
    if (rc < 0)
        fdprintf(2, "edit: end of input, changes to %s not saved\n", name);
    return rc < 0;
}
