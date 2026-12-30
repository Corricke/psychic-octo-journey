#include "game.h"

#define CTRL(c) ((c) & 0x1F)

int turn_based;
static int first_level = 1;     /* -l */

int game_level(int steps)
{
    return first_level + steps < LEVELS ? first_level + steps : LEVELS;
}

/* ---- the screen ---------------------------------------------------------- */

/* A character, with its colour in the upper byte. */
static unsigned short want[ROWS][COLS], shown[ROWS][COLS];

#define TEXT  WHITE             /* on black */
#define BLANK ' '

static int garbled = 1;         /* something else has been written there */
static int scr_row, scr_col, scr_color;         /* the terminal's state */

static char out[1024];
static int out_len;

static void flush(void)
{
    write(1, out, out_len);
    out_len = 0;
}

static void send(char c)
{
    /* An escape sequence goes out in one piece, so that nobody else can
     * write in the middle of it. */
    if (out_len == sizeof(out) ||
        (c == 27 && out_len > (int)sizeof(out) - 32))
        flush();
    out[out_len++] = c;
}

static void send_text(const char *s)
{
    while (*s)
        send(*s++);
}

static void send_number(int v)          /* less than 100 */
{
    if (v >= 10)
        send((char)('0' + v / 10));
    send((char)('0' + v % 10));
}

static void move_to(int row, int col)
{
    if (row == scr_row && col == scr_col)
        return;
    send_text("\x1b[");
    send_number(row + 1);
    send(';');
    send_number(col + 1);
    send('H');
    scr_row = row;
    scr_col = col;
}

static void set_color(int color)
{
    if (color == scr_color)
        return;
    send_text(color & BRIGHT ? "\x1b[1;3" : "\x1b[0;3");
    send((char)('0' + (color & 7)));
    send_text(";4");
    send((char)('0' + (color >> 4)));
    send('m');
    scr_color = color;
}

static void refresh(void)
{
    if (garbled) {
        scr_color = -1;
        set_color(TEXT);
        send_text("\x1b[2J\x1b[H");
        scr_row = scr_col = 0;
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++)
                shown[r][c] = BLANK;
        garbled = 0;
    }
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            if (want[r][c] == shown[r][c])
                continue;
            /* Repeating a few characters is shorter than a jump. */
            if (r != scr_row || c < scr_col || c - scr_col > 4)
                move_to(r, c);
            for (; scr_col <= c; scr_col++) {
                int cell = want[r][scr_col];
                /* The colour of a space is only that behind it. */
                set_color((cell & 0xFF) == ' ' ? (cell >> 8) | (scr_color & 15)
                                               : cell >> 8);
                send((char)cell);
                shown[r][scr_col] = (unsigned short)cell;
            }
        }
    if (out_len)
        flush();
}

void draw_clear(void)
{
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            want[r][c] = BLANK;
}

int draw(int row, int col, int color, const char *text)
{
    for (; *text; text++, col++)
        want[row][col] = (unsigned short)(
            *text == ' ' ? ' ' | (color & 0xF0) << 8
                         : (unsigned char)*text | color << 8);
    return col;
}

int draw_number(int row, int col, int color, unsigned v)
{
    char text[12], *s = text + sizeof(text);
    *--s = '\0';
    do
        *--s = (char)('0' + v % 10);
    while (v /= 10);
    return draw(row, col, color, s);
}

void draw_help(const char *keys)
{
    draw(ROWS - 1, 1, TEXT, keys);
}

/* ---- sound --------------------------------------------------------------- */

static int sound = 1;
static const struct note *tune; /* the next note, or 0 */
static unsigned next_note;      /* when it begins */

static void hush(void)
{
    tune = 0;
    tone(0);
}

void game_sound(const struct note *t)
{
    if (!sound)
        return;
    tune = t;
    next_note = ticks();
}

/* Go on with the tune. How long is it until this has to be done again? */
static unsigned play_on(void)
{
    unsigned now = ticks();
    if (tune && (int)(now - next_note) >= 0) {
        if (tune->ticks) {
            tone(tune->hz);
            next_note = now + tune->ticks;
            tune++;
        } else {
            hush();
        }
    }
    return tune ? next_note - now : FOREVER;
}

/* ---- time and keys ------------------------------------------------------- */

/* Show what has been drawn. Then wait until due (if not 0), or for keys.
 * Returns 1 for keys, 0 for the time, -1 if there are no more keys. */
static int wait(unsigned due, int keys)
{
    refresh();
    for (;;) {
        unsigned n = play_on();
        if (due) {
            int left = (int)(due - ticks());
            if (left <= 0)
                return 0;
            if ((unsigned)left < n)
                n = (unsigned)left;
        }
        if (!keys) {
            sleep(n);
        } else {
            int r = waitkey(n);
            if (r)
                return r;
        }
    }
}

void game_wait(unsigned due)
{
    wait(due, 0);
}

unsigned next_due(unsigned due, unsigned ticks_per_step)
{
    unsigned now = ticks();
    due += ticks_per_step;
    /* If the game was held up, the lost steps must not come all at once. */
    if ((int)(due - now) <= 0)
        due = now + ticks_per_step;
    return due ? due : 1;
}

/* What a byte of input means; 0 if that isn't clear yet. The escape sequence
 * of a key can come in pieces, and its last letter is no key of its own. */
static int decode(unsigned char c)
{
    static enum { NONE, ESC, SEQUENCE } state;

    if (c == 27) {
        state = ESC;
        return 0;
    }
    if (state == ESC) {
        state = c == '[' || c == 'O' ? SEQUENCE : NONE;
        if (state)
            return 0;
    } else if (state == SEQUENCE) {
        if (c >= ' ' && c < '@')
            return 0;
        state = NONE;
        if (c > ' ')
            return c == 'A' ? KEY_UP : c == 'B' ? KEY_DOWN :
                   c == 'C' ? KEY_RIGHT : c == 'D' ? KEY_LEFT : KEY_OTHER;
    }

    if (c >= 'A' && c <= 'Z')
        c = (unsigned char)(c - 'A' + 'a');
    switch (c) {
    case 'w': return KEY_UP;
    case 's': return KEY_DOWN;
    case 'd': return KEY_RIGHT;
    case 'a': return KEY_LEFT;
    case CTRL('c'):
        return KEY_QUIT;
    case CTRL('l'):
        garbled = 1;
        return KEY_OTHER;
    case 'm':
        sound = !sound;
        hush();
        return KEY_OTHER;
    }
    return c;
}

int game_key(unsigned due)
{
    for (;;) {
        unsigned char c;
        int r = wait(due, 1), key;
        if (r == 0)
            return KEY_TIME;
        /* Only one: what comes after the end of the game isn't for it. */
        if (r < 0 || read(0, &c, 1) != 1)
            return KEY_QUIT;
        if ((key = decode(c)))
            return key;
    }
}

/* ---- chance -------------------------------------------------------------- */

static unsigned random_state;
static unsigned seed;
static int seeded;              /* -s: always the same game */

unsigned game_random(unsigned n)
{
    unsigned x = random_state += 0x9E3779B9;
    x = (x ^ x >> 16) * 0x21F0AAAD;
    x = (x ^ x >> 15) * 0x735A2D97;
    return (x ^ x >> 15) % n;
}

/* ---- high scores --------------------------------------------------------- */

/*
 * They are in /<game>.hi, one number per line. Whatever else is in the file,
 * because it was damaged or is somebody else's, counts for nothing.
 */
#define KEPT      5
#define SCORE_MAX 99999999u

static char path[32];
static unsigned best[KEPT];
static int unreadable;          /* the file, so better leave it alone */
static int not_saved;           /* the last attempt has failed */

static unsigned score;          /* of this game, as last drawn */
static int recorded = 1;        /* it is in the list, if it is good enough */
static int place;               /* and there; KEPT if it is not */

/* Put a score where it belongs in the list. */
static int insert(unsigned v)
{
    int i = 0;
    while (i < KEPT && best[i] >= v)
        i++;
    if (i < KEPT) {
        memmove(best + i + 1, best + i,
                (size_t)(KEPT - 1 - i) * sizeof(*best));
        best[i] = v;
    }
    return i;
}

static void load_scores(void)
{
    static char text[512];
    int fd = open(path, O_TRY), n;
    unreadable = fd < 0 && fd != E_MISSING;
    if (fd < 0)
        return;
    n = read(fd, text, sizeof(text));
    unreadable = n < 0;
    close(fd);
    for (int i = 0; i < n; i++) {
        unsigned v = 0;
        int start = i, ok = 1;
        for (; i < n && text[i] != '\n'; i++) {
            if (text[i] == '\r' && i + 1 < n && text[i + 1] == '\n')
                continue;
            ok &= text[i] >= '0' && text[i] <= '9' && i - start < 8;
            v = v * 10 + (unsigned)(text[i] - '0');
        }
        /* A number at the end of the buffer may go on behind it. */
        if (ok && v && (i < n || n < (int)sizeof(text)))
            insert(v);
    }
}

static int save_scores(void)
{
    char text[KEPT * 10], *s = text;
    for (int i = 0; i < KEPT && best[i]; i++) {
        char digits[10];
        int n = 0;
        for (unsigned v = best[i]; v; v /= 10)
            digits[n++] = (char)('0' + v % 10);
        while (n)
            *s++ = digits[--n];
        *s++ = '\n';
    }
    int fd = open(path, O_WRONLY), n = (int)(s - text);
    if (fd < 0)
        return -1;
    int written = write(fd, text, n);
    return close(fd) < 0 || written < n ? -1 : 0;
}

/* The game is over: its score may be one to keep. */
static void record(void)
{
    if (recorded)
        return;
    recorded = 1;
    place = KEPT;
    if (!score || turn_based || (place = insert(score)) == KEPT)
        return;
    /* If something is wrong the kernel says so, right on the console. Let it
     * do that at the top, where it can't scroll. */
    tone(0);                    /* it can take a while */
    refresh();
    set_color(TEXT);
    move_to(0, 0);
    flush();
    not_saved = unreadable || save_scores() < 0;
    garbled = not_saved;
}

void draw_status(const char *title, unsigned points, int level)
{
    int c = 1;
    score = points > SCORE_MAX ? SCORE_MAX : points;
    c = draw(0, c, BRIGHT + YELLOW, title);
    c = draw(0, c + 4, TEXT, "Score ");
    c = draw_number(0, c, BRIGHT + WHITE, score);
    c = draw(0, c + 4, TEXT, "Level ");
    c = draw_number(0, c, BRIGHT + WHITE, (unsigned)level);
    c = draw(0, c + 4, TEXT, "Best ");
    c = draw_number(0, c, BRIGHT + WHITE,
                    score > best[0] && !turn_based ? score : best[0]);
    if (turn_based)
        c = draw(0, c + 4, TEXT, "(doesn't count: -t)");
    draw(0, COLS - 10, TEXT, sound ? "Sound on" : "Sound off");
}

/* ---- the course of a game ------------------------------------------------ */

#define BOX_WIDTH 36

/* One row of a box; returns the next one. */
static int box_row(int row, int color, const char *text)
{
    int left = (COLS - BOX_WIDTH) / 2;
    for (int c = 0; c < BOX_WIDTH; c++)
        draw(row, left + c, ON(BLUE), " ");
    draw(row, left + (BOX_WIDTH - (int)strlen(text)) / 2, color + ON(BLUE),
         text);
    return row + 1;
}

int game_menu(const char *title, int over)
{
    if (over)
        record();

    int row = box_row(over ? 6 : 9, WHITE, "");
    row = box_row(row, BRIGHT + YELLOW, title);
    row = box_row(row, WHITE, "");
    if (over) {
        for (int i = 0; i < KEPT && best[i]; i++) {
            int mine = i == place, color = mine ? BRIGHT + WHITE : WHITE;
            row = box_row(row, color, "");
            draw_number(row - 1, 32, color + ON(BLUE), (unsigned)i + 1);
            draw_number(row - 1, 36, color + ON(BLUE), best[i]);
            if (mine)
                draw(row - 1, 46, color + ON(BLUE), "<--");
        }
        if (not_saved)
            row = box_row(row, BRIGHT + RED, "The scores can't be saved!");
        row = box_row(row, WHITE, "");
        row = box_row(row, WHITE, "N: new game   Q: quit");
    } else {
        row = box_row(row, WHITE, "P: go on   N: new game   Q: quit");
    }
    box_row(row, WHITE, "");

    for (;;) {
        int key = game_key(0);
        if (key == 'q')
            return KEY_QUIT;
        if (key == 'n' || key == KEY_QUIT)
            return key;
        if (key == KEY_OTHER)   /* the sound may be on or off now */
            draw(0, COLS - 10, TEXT, sound ? "Sound on " : "Sound off");
        else if (!over && (key == 'p' || (key >= KEY_UP && key <= KEY_LEFT)))
            return key;
    }
}

/* The number after an option. Returns what follows it, or null if there is
 * none. */
static const char *read_number(const char *args, unsigned *v)
{
    char word[10];              /* so it always fits */
    args = next_word(args, word, sizeof(word));
    if (!args || !word[0])
        return 0;
    *v = 0;
    for (char *p = word; *p; p++) {
        if (*p < '0' || *p > '9')
            return 0;
        *v = *v * 10 + (unsigned)(*p - '0');
    }
    return args;
}

int game_run(const char *name, const char *args, int (*play)(void))
{
    char word[4], none;
    unsigned level = 1;

    while (args && *args) {
        args = next_word(args, word, sizeof(word));
        if (!args) {
            break;
        } else if (strcmp(word, "-l") == 0) {
            args = read_number(args, &level);
        } else if (strcmp(word, "-s") == 0) {
            args = read_number(args, &seed);
            seeded = 1;
        } else if (strcmp(word, "-t") == 0) {
            turn_based = 1;
        } else if (strcmp(word, "-q") == 0) {
            sound = 0;
        } else {
            args = 0;
        }
    }
    if (!args || level < 1 || level > LEVELS) {
        fdprintf(2, "usage: %s [-l level] [-s number] [-t] [-q]\n"
                 "  -l  begin at a level from 1 to %d\n"
                 "  -s  the same game for the same number\n"
                 "  -t  turn by turn: nothing moves without a key\n"
                 "  -q  quiet\n", name, LEVELS);
        return 1;
    }
    first_level = (int)level;
    /* Only the console can be read as well as written. */
    if (write(0, &none, 0) < 0 || read(1, &none, 0) < 0) {
        fdprintf(2, "%s: needs the keyboard and the screen\n", name);
        return 1;
    }
    if (conmode(1) < 0) {
        fdprintf(2, "%s: can't run in the background\n", name);
        return 1;
    }

    /* On the other screen, without a cursor. */
    send_text("\x1b[?1049h\x1b[?25l");
    flush();
    char *s = path;
    *s++ = '/';
    for (const char *p = name; *p; )
        *s++ = *p++;
    memcpy(s, ".hi", 4);
    load_scores();              /* the kernel says so if it is damaged */
    garbled = 1;

    random_state = ticks();
    int key;
    do {
        if (seeded)
            random_state = seed;
        recorded = 0;
        key = play();
        hush();
        record();
    } while (key != KEY_QUIT);

    /* If the terminal has only one screen, that is empty now. */
    send_text("\x1b[0m\x1b[2J\x1b[H\x1b[?1049l\x1b[?25h");
    flush();
    conmode(0);
    printf("%s: %u points\n", name, score);
    if (not_saved)
        fdprintf(2, "%s: the scores could not be saved in %s\n", name, path);
    return 0;
}
