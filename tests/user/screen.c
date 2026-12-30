#include "lib.h"
#include "screen.h"

/*
 * Has the screen as a picture, and says on the console what happens to it.
 * In the foreground it also takes commands from there, one in a line. For
 * test_screen.py, which knows what the picture looks like.
 */

static unsigned char bits[SCREEN_H * SCREEN_PITCH];

static void invert(int x, int y)
{
    bits[y * SCREEN_PITCH + x / 8] ^= (unsigned char)(0x80 >> x % 8);
}

static void draw(void)
{
    memset(bits, 0, sizeof(bits));
    for (int y = 0; y < SCREEN_H; y++)
        for (int x = 0; x < SCREEN_W; x++)
            if (x == 0 || y == 0 || x == SCREEN_W - 1 || y == SCREEN_H - 1 ||
                x == y || ((x / 32 + y / 32) % 2 && (x + y) % 2))
                invert(x, y);
}

/* A black arrow with a white rim, and a cross that isn't symmetric, with its
 * middle at (8, 8). */
static const struct pointer arrow = {
    { 0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00,
      0x7F80, 0x7C00, 0x6C00, 0x4600, 0x0600, 0x0300, 0x0300, 0x0000 },
    { 0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00, 0xFF80,
      0xFFC0, 0xFFE0, 0xFE00, 0xEF00, 0xCF00, 0x0780, 0x0780, 0x0380 },
    0, 0
}, cross = {
    { 0x0180, 0x0180, 0, 0, 0, 0, 0, 0xC003, 0xFFFF, 0, 0, 0, 0, 0, 0,
      0x0180 },
    { 0x0180, 0x0180, 0x0180, 0x0180, 0x0180, 0x0180, 0x0180, 0xFFFF, 0xFFFF,
      0x0180, 0x0180, 0x0180, 0x0180, 0x0180, 0x0180, 0x0180 },
    8, 8
};

static void say_event(const struct event *e)
{
    static const char *const names[] = { "", "key", "down", "up", "move",
                                         "console" };
    printf("%s %d %d b%d m%d", names[e->type], e->x, e->y, e->buttons,
           e->mods);
    for (int i = 0; i < 8 && e->key[i]; i++)
        printf("%s%x", i ? "" : " ", (unsigned char)e->key[i]);
    if (ticks() - e->when > 60 * SECOND)
        printf(" at %u?", e->when);
    printf("\n");
}

/* What is in a row of the console, and the rest of what there is to know. */
static void look(int row)
{
    static struct console_view v;
    int to = CONSOLE_COLS;
    if (console_look(&v) < 0) {
        printf("no console\n");
        return;
    }
    if (row < 0)
        row = v.row;
    while (to && (v.cells[row][to - 1] & 0xFF) == ' ')
        to--;
    for (int i = 0; i < to; i++) {
        unsigned short c = v.cells[row][i];
        if (c >> 8 == 7 && (c & 0xFF) >= ' ' && (c & 0xFF) < 0x7F)
            putc((char)c);
        else
            printf("{%x}", c);
    }
    printf("| %d %d c%d i%d '%s'%s\n", v.row, v.col, v.cursor_shown, v.idle,
           v.running, v.marks ? " marks" : "");
}

/* How each row begins, and which ones go on in the next. */
static void rows(void)
{
    static struct console_view v;
    console_look(&v);
    for (int i = 0; i < CONSOLE_ROWS; i++)
        printf(v.goes_on[i] ? "%c>" : "%c", v.cells[i][0] & 0xFF);
    printf("\n");
}

/* What becomes of characters of two bytes when there is no room for all of
 * one, and when only the first byte of one has been read? Returns how much
 * went wrong. */
static int half_letters(void)
{
    static char text[4098], got[4098];
    int n = 0, wrong = 0;
    memset(text, 'y', 4095);
    memcpy(text + 4095, "\xc3\xa9", 3);
    conmode(1);
    wrong += console_type(text, 4097) != 4095;
    console_type(0, 0);                         /* forget all of that */
    wrong += waitkey(0) != 0;

    /* Now it fits, but has to make room for Ctrl-C. */
    wrong += console_type(text + 1, 4096) != 4096;
    wrong += console_type("\x03", 1) != 1;
    while (waitkey(0) > 0)
        n += read(0, got + n, sizeof(got) - (unsigned)n);
    wrong += n != 4095 || got[4093] != 'y' || got[4094] != 3;

    console_type("\xc3\xa9\xc3\xa9y", 5);
    read(0, got, 1);
    console_type(0, 0);
    console_type("x", 1);
    wrong += read(0, got, sizeof(got)) != 2 || memcmp(got, "\xa9x", 2) != 0;
    conmode(0);
    return wrong;
}

/* \n and \xNN in a word become characters, and a \ alone ends it. */
static int unescape(char *s)
{
    char *to = s;
    for (; *s; s++) {
        if (*s != '\\') {
            *to++ = *s;
        } else if (s[1] == 'n') {
            *to++ = '\n';
            s++;
        } else if (s[1] == 'x') {
            static const char hex[] = "0123456789abcdef";
            *to++ = (char)((strchr(hex, s[2]) - hex) << 4 |
                           (strchr(hex, s[3]) - hex));
            s += 3;
        }
    }
    *to = '\0';
    return (int)(to - s);
}

/* How many calls accept what makes no sense? */
static int bad_calls(void)
{
    static struct machine m;
    static struct event e;
    static struct keyboard_layout l;
    char *end = (char *)0x40400000;     /* of the stack, and of all memory */
    char text[8];
    return (screen_show(bits, -1, 10) != -1) +
           (screen_show(bits, 0, SCREEN_H + 1) != -1) +
           (screen_show(bits, 10, 9) != -1) +
           (screen_show(bits, 0x10000000, 0x10000001) != -1) +
           (screen_show((unsigned char *)end - 100, 0, 10) != -1) +
           (screen_show(0, 0, 1) != -1) +
           (screen_show((unsigned char *)0xB8000, 0, 1) != -1) +
           (screen_show(bits, 5, 5) != 0) +
           (next_event((struct event *)(end - 4), 0) != -1) +
           (next_event((struct event *)0x10000, 0) != -1) +
           (set_pointer((const struct pointer *)(end - 60)) != -1) +
           (console_look((struct console_view *)(end - 4000)) != -1) +
           (console_type((const char *)0x10000, 5) != -1) +
           (console_type(text, -1) != -1) +
           (console_type(text, 0) != 0) +
           (last_message((char *)0x10000, 5) != -1) +
           (last_message(text, 0) != -1) +
           (last_message(text, -5) != -1) +
           (remove((const char *)0x10000) != -1) +
           (rename("/hello.txt", (const char *)0x10000) != -1) +
           (rename((const char *)0x10000, "/hello.txt") != -1) +
           (make_dir(end - 1 < end ? (const char *)0xFFFFFFFF : "") != -1) +
           (machine_info((struct machine *)0x10000) != -1) +
           (power(0) != -1) + (power(3) != -1) +
           (setting(SET_KEYBOARD, 8) != -1) +
           (setting(SET_BACKGROUND, BACKGROUNDS) != -1) +
           (setting(SET_WINDOWS, 0) != -1) + (setting(SETTINGS, 0) != -1) +
           (setting(-1, -1) != -1) +
           (keyboard_layout(8, &l) != -1) + (keyboard_layout(-1, &l) != -1) +
           (keyboard_layout(0, (struct keyboard_layout *)0x10000) != -1) +
           (keyboard_layout(0, (struct keyboard_layout *)(end - 40)) != -1) +
           (keyboard_layout(0, &l) != 1) + (strcmp(l.name, "us") != 0) +
           (discard(99) != -1) + (_sys(45, 0, 0, 0) != -1) +
           (next_event(&e, 0) < 0) + (machine_info(&m) != 0);
}

/* Where a program wrongly gets something that hasn't got the screen. */
static int without_screen(void)
{
    static struct event e;
    static struct console_view v;
    static struct keyboard_layout l;
    char text[8];
    return (screen_show(bits, 0, 1) != -1) + (next_event(&e, 0) != -1) +
           (set_pointer(&arrow) != -1) + (console_look(&v) != -1) +
           (console_type("x", 1) != -1) + (last_message(text, 8) != -1) +
           (setting(SET_SOUND, 0) != -1) + (keyboard_layout(0, &l) != -1) +
           (power(POWER_OFF) != -1) + (screen_take(0) != -1);
}

static void spin(unsigned n)
{
    for (unsigned start = ticks(); ticks() - start < n; )
        ;
}

static int number(const char **args)
{
    char word[16];
    *args = next_word(*args, word, sizeof(word));
    return parse_count(word);
}

static void command(const char *line)
{
    char word[256], other[256];
    const char *args = next_word(line, word, sizeof(word));
    int r = 0;

    if (strcmp(word, "take") == 0 || strcmp(word, "give") == 0) {
        r = screen_take(*word == 't');
        draw();
    } else if (strcmp(word, "show") == 0) {
        draw();
        r = screen_show(bits, 0, SCREEN_H);
    } else if (strcmp(word, "box") == 0) {
        int x = number(&args), y = number(&args);
        int w = number(&args), h = number(&args);
        for (int j = y; j < y + h; j++)
            for (int i = x; i < x + w; i++)
                invert(i, j);
        r = screen_show(bits, y, y + h);
    } else if (strcmp(word, "pointer") == 0) {
        r = number(&args);
        r = set_pointer(r == 0 ? 0 : r == 1 ? &arrow : &cross);
    } else if (strcmp(word, "look") == 0) {
        look(number(&args));
    } else if (strcmp(word, "rows") == 0) {
        rows();
    } else if (strcmp(word, "marks") == 0) {
        printf("\x1b[?2004%c", number(&args) ? 'h' : 'l');
    } else if (strcmp(word, "type") == 0) {
        static char text[256];
        memcpy(text, args, strlen(args) + 1);
        unescape(text);
        r = console_type(text, (int)strlen(text));
    } else if (strcmp(word, "fill") == 0) {
        static char many[5000];
        memset(many, 'y', sizeof(many));
        r = console_type(many, sizeof(many));
        sleep((unsigned)number(&args));     /* and nobody reads it */
        r += console_type(many, sizeof(many));
    } else if (strcmp(word, "half") == 0) {
        r = half_letters();
    } else if (strcmp(word, "message") == 0) {
        static char text[1100];
        int n = *args ? number(&args) : (int)sizeof(text);
        r = last_message(text, n);
        printf("<%s>", text);
    } else if (strcmp(word, "remove") == 0) {
        next_word(args, word, sizeof(word));
        r = remove(word);
    } else if (strcmp(word, "mkdir") == 0) {
        next_word(args, word, sizeof(word));
        r = make_dir(word);
    } else if (strcmp(word, "rename") == 0) {
        args = next_word(args, word, sizeof(word));
        next_word(args, other, sizeof(other));
        r = rename(word, other);
    } else if (strcmp(word, "open") == 0) {
        next_word(args, word, sizeof(word));
        r = open(word, O_WRONLY);
        write(r, "not finished", 12);
    } else if (strcmp(word, "info") == 0) {
        static struct machine m;
        r = machine_info(&m);
        printf("%d-%d-%d %d:%d:%d disk %u %u memory %u %u changes %u v%s ",
               m.year, m.month, m.day, m.hour, m.minute, m.second,
               m.disk_total, m.disk_free, m.memory_total, m.memory_free,
               m.disk_changes, m.version);
    } else if (strcmp(word, "power") == 0) {
        r = power(number(&args));
    } else if (strcmp(word, "hold") == 0) {
        waitkey(FOREVER);               /* and take no events meanwhile */
    } else if (strcmp(word, "spin") == 0) {
        spin((unsigned)number(&args));
    } else if (strcmp(word, "sleep") == 0) {
        sleep((unsigned)number(&args));
    } else if (strcmp(word, "again") == 0) {
        for (int n = number(&args); n > 0; n--)
            r |= screen_take(0) | screen_take(1);
    } else if (strcmp(word, "bad") == 0) {
        r = bad_calls();
    } else if (strcmp(word, "without") == 0) {
        r = without_screen();
    } else if (strcmp(word, "crash") == 0) {
        *(volatile int *)16 = 1;
    } else if (strcmp(word, "end") == 0) {
        exit(number(&args));
    } else {
        r = -99;
    }
    printf("%s: %d\n", line, r);
}

int main(const char *args)
{
    static struct reader r;
    struct event e;
    int front = conmode(0) == 0;

    if (screen_take(1) < 0) {
        printf("no screen\n");
        return 3;
    }
    draw();
    screen_show(bits, 0, SCREEN_H);
    set_pointer(&arrow);
    reader_init(&r, 0);
    if (*args == 'x')
        *(volatile int *)16 = 1;
    if (*args != 'q')
        printf("screen: here\n");

    for (;;) {
        /* In the background it says less, or it would go on for ever: that
         * changes the console, too. */
        if (!front) {
            static struct console_view v, last;
            next_event(&e, FOREVER);
            if (e.type == EV_KEY && strchr("pr", *e.key))
                power(*e.key == 'p' ? POWER_OFF : POWER_RESTART);
            if (e.type == EV_KEY && *e.key == 't')
                console_type("echo typed\n", 11);
            if (e.type == EV_KEY && *e.key == 'q')
                return *args == 'q' ? 0 : 5;
            console_look(&v);
            if (*args == 'i' && (v.idle != last.idle ||
                                 strcmp(v.running, last.running) != 0))
                printf("idle %d '%s'\n", v.idle, v.running);
            last = v;
            continue;
        }
        if (next_event(&e, 3) > 0)
            say_event(&e);      /* and all others first */
        else if (r.pos < r.len || waitkey(0) > 0) {
            char *line = read_line(&r);
            if (!line)
                return 0;
            command(line);
            free(line);
        }
    }
}
