#include "lib.h"

/*
 * edit <file>: a full-screen text editor for the 80x25 screen and for
 * serial terminals, many of which have only 24 rows.
 *
 * The text is one buffer with a gap at the place of the last edit, so
 * typing never moves more than the text between two edits. Lines are not
 * indexed: they are found by looking for newlines around the cursor.
 *
 * Every edit is remembered as a step that Ctrl-Z can take back. There is
 * room for a lot of them, but if the text needs the memory, the history
 * is what has to go.
 *
 * The screen is composed in memory after each batch of keys and compared
 * with what is already there, and only the difference is sent. Everything
 * is drawn with absolute positions, which also works in a terminal window
 * that is larger.
 *
 * Positions in the text count bytes, but the cursor moves by characters. It
 * is never inside of one, nor between a CR and its LF. A byte that isn't
 * part of a character in UTF-8 counts as one of its own, and stays what it
 * is.
 */

#define CTRL(c) ((c) & 0x1F)

#define COLS      79            /* writing the 80th would wrap */
#define TEXT_ROWS 22
#define STATUS    22
#define HELP      23
#define ROWS      24
#define REDRAW    44            /* the column of a hint in the status line */

#define SAVE_MAX  (1024 * 1024) /* the kernel's limit for a written file */
#define PATH_SIZE 256           /* and for a path, with the NUL */
#define TAB       8
#define GROW      65536         /* get memory in portions of this size */

/* ---- memory ------------------------------------------------------------- */

/*
 * The text, the lines that were cut and the history lie back to back, in
 * this order, and those behind the one that grows move. This leaves no
 * holes: whatever the history gives up is there for the other two. As the
 * memory comes straight from the kernel, nothing here may use malloc.
 */
static char *buf, *cut, *kept;
static int cap, cut_cap, kept_cap;      /* their sizes */
static int total;                       /* what we got from the kernel */

/* Make sure of n unused bytes behind all three, and some to spare, or every
 * key would have to move all that is there. Returns how many the caller may
 * take, 0 if it can't have n. */
static int get_memory(int n)
{
    int used = cap + cut_cap + kept_cap, spare = GROW;
    while (used + n + spare > total) {
        char *p = sbrk((unsigned)(used + n + spare - total));
        if (p != (char *)-1) {
            if (total == 0)
                buf = cut = kept = p;
            total = used + n + spare;
        } else if (spare) {
            spare /= 2;
        } else {
            return 0;
        }
    }
    return n + spare;
}

/* ---- the history -------------------------------------------------------- */

/*
 * A step put bytes into the text or took some out, all in one place. The
 * bytes that are in the text now need no second copy. The others are in
 * "kept", which has a gap like the text: in front of it is what the steps
 * took out, the oldest first, and behind it is what undoing took out, the
 * next to be redone first.
 */
enum {
    NONE,
    TYPED, PASTED,              /* these put bytes in */
    BACKSPACED, DELETED, CUT,   /* and these took them out */
};

#define STEPS_MAX 2000
#define KEPT_MAX  (1024 * 1024) /* new steps keep no more than this */

static struct step {
    int kind;
    int pos, len;               /* the bytes, as offsets into the text */
    int cursor;                 /* where it was before */
} steps[STEPS_MAX];
static int count;               /* steps that we know */
static int done;                /* those not undone; they come first */
static int saved;               /* what done was when the text was saved, */
                                /* -1 if no step leads back there */
static int forgotten;           /* there were older steps */

static int kept_size;           /* bytes in it; the gap is the rest */
static int kept_gap;            /* offset of the gap */

static int modified(void)
{
    return done != saved;
}

/* What undoing took out. */
static char *kept_behind(void)
{
    return kept + kept_cap - (kept_size - kept_gap);
}

/* Make the gap in kept at least n bytes wide. */
static int reserve_kept(int n)
{
    if (kept_cap - kept_size >= n)
        return 0;
    int more = get_memory(kept_size + n - kept_cap);
    if (more == 0)
        return -1;
    char *behind = kept_behind();
    memmove(behind + more, behind, (size_t)(kept_size - kept_gap));
    kept_cap += more;
    return 0;
}

static int taken(const struct step *s)
{
    return s->kind >= BACKSPACED ? s->len : 0;
}

/* Forget the n oldest steps, none of them an undone one. */
static void forget(int n)
{
    int len = 0;
    if (n == 0)
        return;
    for (int i = 0; i < n; i++)
        len += taken(&steps[i]);
    memmove(kept, kept + len, (size_t)(kept_gap - len));
    kept_gap -= len;
    kept_size -= len;
    memmove(steps, steps + n, (size_t)(count - n) * sizeof(*steps));
    count -= n;
    done -= n;
    saved = saved < n ? -1 : saved - n;
    forgotten = 1;
}

/* Forget the steps that were undone. */
static void forget_undone(void)
{
    count = done;
    kept_size = kept_gap;
    if (saved > done)
        saved = -1;
}

/* Make room for n bytes that a new step takes out, if there is no other
 * way at the cost of the oldest steps. No undone steps are left by now. */
static int make_room(int n)
{
    for (;;) {
        int room = kept_cap, left = kept_size, i = 0;
        if (kept_size + n > KEPT_MAX)
            room = KEPT_MAX;
        else if (reserve_kept(n) == 0)
            return 0;
        if (done == 0)
            return -1;
        /* A good part at once, or every key would move the rest. */
        while (i < done && left + n > room - room / 8)
            left -= taken(&steps[i++]);
        forget(i);
    }
}

/* get_memory for the text and the cut lines, which matter more. */
static int demand(int n)
{
    int got = get_memory(n);
    if (got || kept_cap == 0)
        return got;
    if (n > kept_cap && get_memory(n - kept_cap) == 0)
        return 0;               /* what the history has isn't enough */
    forget(done);
    forget_undone();
    kept_cap = 0;
    return get_memory(n);
}

/* ---- the text ---------------------------------------------------------- */

static int size;                /* bytes in buf; the gap is the rest */
static int gap;                 /* offset of the gap */

static int cur;                 /* the cursor, an offset into the text */
static int line_no;             /* its line, counted from 0 */
static int goal = -1;           /* column to keep in vertical moves */
static int top;                 /* start of the first line on the screen */
static int left;                /* first column on the screen */

static char name[PATH_SIZE];
static int on_disk;             /* name is the file that we read or wrote */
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
    int more = demand(size + n - cap), tail = size - gap;
    if (more == 0) {
        say("Out of memory, nothing changed");
        return -1;
    }
    /* The end of the text, the cut lines and the history all move. */
    memmove(buf + cap - tail + more, buf + cap - tail,
            (size_t)(tail + cut_cap + kept_cap));
    cap += more;
    cut += more;
    kept += more;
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

/* What a byte that isn't UTF-8 counts as. No character has this number, and
 * no key either. */
#define RAW 0x200000

/* The character at a position that isn't the end, and its bytes in *len. */
static int char_at(int pos, int *len)
{
    int c = at(pos);
    if (c >= 0x80) {
        char s[4];
        unsigned code;
        int n = 0;
        while (n < 4 && pos + n < size) {
            s[n] = (char)at(pos + n);
            n++;
        }
        *len = utf8_get(s, (unsigned)n, &code);
        if (*len)
            return (int)code;
        c += RAW;
    }
    *len = 1;
    return c;
}

static int next_char(int pos)
{
    int len;
    if (pos == size)
        return pos;
    if (is_crlf(pos))
        return pos + 2;
    char_at(pos, &len);
    return pos + len;
}

/* Where the character begins that the byte at a position belongs to. */
static int char_start(int pos)
{
    int len;
    if (is_crlf(pos - 1))
        return pos - 1;
    for (int p = pos; p > pos - 4 && p >= 0 && pos < size; p--) {
        if ((at(p) & 0xC0) != 0x80) {
            char_at(p, &len);
            return p + len > pos ? p : pos;
        }
    }
    return pos;
}

static int prev_char(int pos)
{
    return pos == 0 ? pos : char_start(pos - 1);
}

static int advance(int col, int c)
{
    return c == '\t' ? (col / TAB + 1) * TAB : col + 1;
}

static int column(int pos)
{
    int col = 0, len;
    for (int p = line_start(pos); p < pos; p += len)
        col = advance(col, char_at(p, &len));
    return col;
}

/* The place in a line that is closest to a column, from the left. */
static int at_column(int line, int col)
{
    int end = line_end(line), c = 0, len;
    while (line < end && (c = advance(c, char_at(line, &len))) <= col)
        line += len;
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
}

/* When bytes meet they can become one character, with the cursor in it. */
static void leave_char(void)
{
    go_to(char_start(cur));
}

/* Put bytes in where there is room for them already. Undoing Backspaces
 * needs them in reverse. */
static void put_in(const char *s, int n, int reverse)
{
    touch();
    for (int i = 0; i < n; i++)
        buf[gap + i] = s[reverse ? n - 1 - i : i];
    gap += n;
    size += n;
    go_to(cur + n);
    leave_char();
}

static void take_out(int n)
{
    touch();
    size -= n;                  /* the gap swallows them */
    leave_char();
}

/* Keep the n bytes at the cursor for undo; there is room for them. A run
 * of Backspaces takes the last byte first, so it is kept in reverse. */
static void keep(int kind, int n)
{
    for (int i = 0; i < n; i++)
        kept[kept_gap++] = (char)at(cur + (kind == BACKSPACED ? n - 1 - i : i));
    kept_size += n;
}

static int did;                 /* the kind of step the last key made */
static int doing;               /* and this one, NONE so far */
static int was;                 /* the cursor before this key */
static int pasting;             /* the terminal is sending a paste */

/* Do n more bytes belong to the last step? A run of the same key is one
 * step. Typed text is one until Enter, but if it was pasted in the
 * terminal, which looks like typing, it is one with all its lines. */
static int continues(int kind, int n, int newline)
{
    /* A paste gets a newline at its end. */
    if (done == 0 || (kind != doing && (kind != did || kind == PASTED)))
        return 0;
    /* Not if leave_char has moved the cursor away from it. */
    const struct step *s = &steps[done - 1];
    if (cur != (kind == BACKSPACED ? s->pos - n :
                kind > BACKSPACED ? s->pos : s->pos + s->len))
        return 0;
    return kind != TYPED || pasting || (!newline && at(cur - 1) != '\n');
}

/* Remember that n bytes are about to be put in or taken out here. */
static void record(int kind, int n, int newline)
{
    int more = continues(kind, n, newline);
    forget_undone();
    if (kind >= BACKSPACED) {
        if (make_room(n) < 0) {
            say("No memory left to undo this");
            saved = -1;
            forgotten = 1;
            return;
        }
        keep(kind, n);
    }
    doing = kind;
    if (more && done > 0) {     /* making room may have cost the step */
        struct step *s = &steps[done - 1];
        s->len += n;
        if (kind == BACKSPACED)
            s->pos = cur;
        return;
    }
    if (done == STEPS_MAX)
        forget(STEPS_MAX / 8);
    steps[done++] = (struct step){ kind, cur, n, was };
    count = done;
}

static void insert(int kind, const char *s, int n)
{
    if (reserve(n) < 0)
        return;
    record(kind, n, s[n - 1] == '\n');
    put_in(s, n, 0);
}

static void erase(int kind, int n)
{
    if (n == 0)
        return;
    record(kind, n, 0);
    take_out(n);
}

/* Go where a step is. Scroll there while the lines are still the ones on
 * the screen. */
static void follow_cursor(int col);
static void go_to_step(const struct step *s)
{
    go_to(s->pos);
    follow_cursor(column(cur));
}

/* Undo and redo only go back to where the text has been before, so there
 * is room for it. The same goes for kept when redoing. */
static void undo(void)
{
    if (done == 0) {
        say(forgotten ? "Can't undo any further" : "Nothing to undo");
        return;
    }
    const struct step *s = &steps[done - 1];
    int lost = 0;

    go_to_step(s);
    if (s->kind >= BACKSPACED) {
        kept_gap -= s->len;
        kept_size -= s->len;
        put_in(kept + kept_gap, s->len, s->kind == BACKSPACED);
    } else {
        lost = reserve_kept(s->len) < 0;
        if (!lost) {
            kept_size += s->len;
            char *to = kept_behind();
            for (int i = 0; i < s->len; i++)
                to[i] = (char)at(cur + i);
        }
        take_out(s->len);
    }
    go_to(s->cursor);
    done--;
    if (lost) {
        forget_undone();
        say("No memory left to redo this");
    }
}

static void redo(void)
{
    if (done == count) {
        say("Nothing to redo");
        return;
    }
    const struct step *s = &steps[done];

    go_to_step(s);
    if (s->kind >= BACKSPACED) {
        keep(s->kind, s->len);
        take_out(s->len);
    } else {
        put_in(kept_behind(), s->len, 0);
        kept_size -= s->len;
    }
    done++;
}

/* Enter ends the line the way the rest of the file does. */
static void split_line(int kind)
{
    int end = line_end(cur), line = line_start(cur);
    int crlf = end < size ? at(end) == '\r' : line > 0 && is_crlf(line - 2);
    if (crlf)
        insert(kind, "\r\n", 2);
    else
        insert(kind, "\n", 1);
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

static int cut_len;             /* bytes in cut, which Ctrl-K took */

static void cut_line(int more)  /* more: add to the lines already cut */
{
    int line = line_start(cur), end = next_line(cur);
    int n = (end < 0 ? size : end) - line, old = more ? cut_len : 0;

    if (n == 0)
        return;
    if (old + n > cut_cap) {
        int extra = demand(old + n - cut_cap);
        if (extra == 0) {
            say("Out of memory, nothing cut");
            return;
        }
        memmove(kept + extra, kept, (size_t)kept_cap);
        cut_cap += extra;
        kept += extra;
    }
    for (int i = 0; i < n; i++)
        cut[old + i] = (char)at(line + i);
    cut_len = old + n;
    go_to(line);
    erase(CUT, n);
}

/* The last line of a file may have been cut without a newline. It needs
 * one when it is put in front of other text. */
static void paste(void)
{
    int more = cur < size, end = cur + cut_len;
    if (cut_len == 0 || reserve(cut_len + 2) < 0)
        return;
    insert(PASTED, cut, cut_len);
    if (more && cut[cut_len - 1] != '\n') {
        go_to(end);             /* see leave_char */
        split_line(PASTED);
    }
}

/* ---- the screen --------------------------------------------------------- */

#define REVERSE 0x1000000
#define BLANK   ' '

static int want[ROWS][COLS];    /* character and REVERSE */
static int shown[ROWS][COLS];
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

/* What is in s goes out in one piece, so that nobody else can write in the
 * middle of an escape sequence. */
static void send(const char *s)
{
    int len = (int)strlen(s);
    if (out_len + len > (int)sizeof(out))
        flush();
    memcpy(out + out_len, s, (size_t)len);
    out_len += len;
}

static void send_cell(int cell)
{
    char s[5];
    s[utf8_put((unsigned)(cell & ~REVERSE), s)] = '\0';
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
    const int *w = want[row];
    int *s = shown[row];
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

/* Terminals would obey control characters, disagree about what isn't UTF-8,
 * and need two columns for some characters or none: these stand out as a
 * reversed "?". */
static int visible(int c)
{
    return utf8_plain((unsigned)c) ? c : '?' | REVERSE;
}

/* The character at the start of a string that isn't empty; moves on. */
static int take(const char **s)
{
    unsigned c;
    int len = utf8_get(*s, 4, &c);
    if (!len)
        c = RAW + (unsigned char)**s;
    *s += len ? len : 1;
    return (int)c;
}

/* Put text on the status line; returns where it ends. */
static int put(int col, const char *s)
{
    while (*s && col < COLS)
        want[STATUS][col++] = visible(take(&s)) ^ REVERSE;
    return col;
}

/* The same in limited room, leaving out the beginning if necessary. */
static int put_tail(int col, const char *s, int room)
{
    int len = 0;
    for (const char *p = s; *p; take(&p))
        len++;
    if (len <= room)
        return put(col, s);
    for (len -= room > 3 ? room - 3 : 0; len > 0; len--)
        take(&s);
    return put(put(col, "..."), s);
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
    if (modified())
        c = put(c, " [modified]");
    c = put(c + 2, message);
    want[STATUS][right - 1] = BLANK | REVERSE;
    put(right, where);
    /* The row below is full. It helps if the kernel has said something, or
     * the terminal has lost what was there. */
    if (c < REDRAW && right > REDRAW + 9)
        put(REDRAW, "^L Redraw");
    return -1;
}

static void compose_line(int row, int pos)
{
    int *w = want[row];
    int end = line_end(pos), col = 0, len;

    if (left > 0 && pos < end)
        w[0] = '<' | REVERSE;
    for (; pos < end; pos += len) {
        int c = char_at(pos, &len), from = col - left;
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
        : " ^S Save ^O Save as ^Q Quit ^F Find ^G Next ^K Cut ^U Paste"
          " ^Z Undo ^Y Redo";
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

/* A key is a character, or one byte and RAW if that isn't UTF-8, or: */
enum {
    KEY_UP = 0x110000, KEY_DOWN, KEY_RIGHT, KEY_LEFT, KEY_HOME, KEY_END,
    KEY_DELETE, KEY_PGUP, KEY_PGDN, KEY_ESC,
    KEY_OTHER,                  /* one that we have no use for */
    KEY_NONE,                   /* no more input */
};

static int unread = -1;         /* a key for get_key to return once more */
static int late;                /* the last key was first taken for Esc */
static int marked;              /* the terminal says that a paste goes on */

/* One key, after bringing the screen up to date if we have to wait. */
static int get_key(void)
{
    static unsigned char in[256];
    static int in_len, in_pos;
    static int esc, param;      /* esc: 1 after ESC, 2 inside ESC [ ... */
    static char part[4];        /* a character of which more has to come, */
    static int have, bad;       /* or, if bad is set, never will */

    if (unread >= 0) {
        int key = unread;
        unread = -1;
        return key;
    }
    late = 0;
    for (;;) {
        if (bad) {
            int key = RAW + (unsigned char)part[0];
            memmove(part, part + 1, (size_t)--have);
            bad = have > 0;
            return key;
        }
        if (in_pos == in_len) {
            refresh();
            unsigned before = ticks();
            in_pos = 0;
            in_len = read(0, in, sizeof(in));
            if (in_len <= 0) {
                in_len = 0;
                bad = have > 0;
                if (bad)
                    continue;
                return KEY_NONE;
            }
            /* A sequence may be cut in two by read(), but its bytes come
             * at once: after a pause, the ESC was the Esc key. And a key
             * without a pause was typed before the message could be read,
             * maybe during a long save that failed. */
            unsigned pause = ticks() - before;
            if (pause > 10) {
                esc = 0;
                message[0] = '\0';
                if (pause > 200)
                    marked = 0;         /* its end must have been lost */
                if (!marked) {
                    if (pasting || in_len > 8)
                        doing = NONE;
                    pasting = 0;
                }
            }
            /* Not every terminal marks a paste, but nobody types this many
             * at once: then it lasts until the next pause. It is a step of
             * its own. */
            if (in_len > 8)
                pasting = 1;
        }

        int c = in[in_pos++];
        if (have && (c & 0xC0) != 0x80) {
            bad = 1;
            in_pos--;
        } else if (c >= 0x80 && !esc) {
            unsigned code;
            part[have++] = (char)c;
            if (have <= utf8_rest((unsigned char)part[0]))
                continue;
            if (utf8_get(part, (unsigned)have, &code)) {
                have = 0;
                return (int)code;
            }
            bad = 1;
        } else if (c == 27) {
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
            if (c >= 0x80)      /* a character comes in between */
                in_pos--;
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
                case 200: marked = pasting = 1; break;
                case 201: marked = pasting = 0; break;
                }
            }
            return KEY_OTHER;
        } else {
            return c;
        }
    }
}

static int is_text(int key)
{
    return key == '\t' || key >= RAW ||
           (key >= ' ' && key < KEY_UP && key != 0x7F);
}

/* The bytes of a key that is text. Returns how many. */
static int key_text(int key, char s[4])
{
    if (key < RAW)
        return utf8_put((unsigned)key, s);
    *s = (char)key;
    return 1;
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
        char typed[4];
        int n = is_text(key) ? key_text(key, typed) : 0;
        if (key == '\r' || key == '\n')
            return 1;
        if ((key == '\b' || key == 0x7F) && len > 0)
            while (--len > 0 && (s[len] & 0xC0) == 0x80)
                ;               /* a character can have several bytes */
        else if (key == CTRL('u'))
            len = 0;
        else if (len + n < max) {
            memcpy(s + len, typed, (size_t)n);
            len += n;
        }
        s[len] = '\0';
    }
    return 0;
}

/* Returns 'y' or 'n', or KEY_ESC if cancelled. */
static int ask_yes_no(const char *question)
{
    int key;
    do
        key = (int)utf8_small((unsigned)get_reply(question, 0));
    while (key != 'y' && key != 'n' && key != KEY_ESC);
    return key;
}

/* ---- commands ----------------------------------------------------------- */

/* Read the file. Returns -1 with a message if it can't be edited. */
static int load(void)
{
    const char *why = 0;
    int fd = open(name, O_RDONLY), n = 0;
    if (fd == E_MISSING) {
        say("New file");
        return 0;
    }
    if (fd < 0)
        return -1;              /* the kernel has said why */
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

static int write_file(const char *path)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        say("NOT SAVED: can't write that file");
        return -1;
    }
    move_gap(size);             /* one write needs the least memory there */
    int written = write(fd, buf, size), closed = close(fd);
    if (written == size && closed == 0)
        return 0;
    say(written < size ? "NOT SAVED: out of memory"
                       : "NOT SAVED: disk full or write error");
    saved = -1;                 /* so that quitting asks, whatever happened */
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
            garbled = 1;        /* the kernel has written a message */
            if (fd != E_MISSING) {
                say("NOT SAVED: can't write to that name");
                return -1;
            }
        }
    }
    if (write_file(path) < 0) {
        garbled = 1;
        return -1;
    }
    if (path != name)
        add(name, path);
    on_disk = 1;
    saved = done;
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
    if (!modified())
        return 1;
    int key = ask_yes_no("Save the changes before quitting? (y/n) ");
    return key == 'n' || (key == 'y' && save(name) == 0);
}

static char pattern[120];

static int matches(int pos)
{
    int len;
    for (const char *p = pattern; *p; pos += len)
        if (pos >= size || utf8_small((unsigned)char_at(pos, &len)) !=
                           utf8_small((unsigned)take(&p)))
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
        pos = pos < size ? next_char(pos) : 0;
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
    char question[2 * COLS], word[sizeof(pattern)] = "";
    char *p = add(question, "Find");
    if (pattern[0]) {           /* Enter alone looks for it again */
        const char *rest = pattern, *from = pattern;
        for (int i = 0; *rest && i < 20; i++)
            take(&rest);
        p = add(p, " [");
        while (from < rest)
            *p++ = *from++;
        p = add(p, *rest ? "...]" : "]");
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
        did = doing;
        doing = NONE;
        was = cur;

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
            split_line(TYPED);
            break;
        case '\b': case 0x7F: {
            int n = cur - prev_char(cur);
            go_to(cur - n);
            erase(BACKSPACED, n);
            break;
        }
        case KEY_DELETE:
            erase(DELETED, next_char(cur) - cur);
            break;
        case CTRL('k'):
            cut_line(last == CTRL('k'));
            break;
        case CTRL('u'): paste(); break;
        case CTRL('z'): undo(); break;
        case CTRL('y'): redo(); break;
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
            return modified() ? -1 : 0;
        default:
            if (is_text(key)) {
                char typed[4];
                insert(TYPED, typed, key_text(key, typed));
            }
        }
        last = key;
    }
}

int main(const char *args)
{
    const char *rest = next_word(args, name, sizeof(name));
    if (!rest || !name[0] || *rest || name[0] == '-') {
        fdprintf(2, "usage: edit <file>\n");
        return 1;
    }
    if (load() < 0)
        return 1;
    if (conmode(1) < 0) {
        fdprintf(2, "edit: can't run in the background\n");
        return 1;
    }

    /* On the other screen; and have the terminal mark what is pasted. */
    send("\x1b[?1049h\x1b[?2004h");
    int rc = edit();
    clear_screen();             /* the terminal may have only one */
    send("\x1b[?2004l\x1b[?1049l");
    flush();
    conmode(0);                 /* now others may write there again */
    if (rc < 0)
        fdprintf(2, "edit: end of input, changes to %s not saved\n", name);
    return rc < 0;
}
