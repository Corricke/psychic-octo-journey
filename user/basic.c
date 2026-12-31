#include "lib.h"
#include "screen.h"
#include "basic/basic.h"
#include "basic/disk.h"

/* basic <file>: run a program in BASIC, with text on the console. The
 * interpreter is in user/basic; this gives it a screen, keys and sound. */

#define ROWS 25
#define COLS 80
#define TICK_MOST 10            /* what is printed is seen after so many */

static int console_in, console_out;     /* or a file or a pipe */

/* ---- output ------------------------------------------------------------- */

static char out[1024];
static int out_length;
static unsigned out_time;       /* when it was written last */
static int in_line;             /* the cursor isn't at the left */

static int raw;                 /* the keys come one by one, without echo */

static void end(int code)
{
    if (raw)
        conmode(0);
    exit(code);
}

static void flush(void)
{
    int n = out_length;
    out_length = 0;
    out_time = ticks();
    if (n && write(1, out, n) != n)
        end(1);                 /* the kernel has said why, or nobody reads
                                 * the pipe any more */
}

static void put(const char *s, int n)
{
    for (; n > 0; n--) {
        if (out_length == sizeof(out))
            flush();
        in_line = *s != '\n';
        out[out_length++] = *s++;
    }
}

static void print(void *data, const char *s, int n)
{
    (void)data;
    put(s, n);
}

/* There is no place to go to in a file. */
static void place(int row, int column)
{
    char text[24];
    if (!console_out)
        return;
    snprintf(text, sizeof(text), "\x1b[%d;%dH", row < ROWS ? row : ROWS,
             column < COLS ? column : COLS);
    put(text, (int)strlen(text));
    in_line = column > 1;
}

static void locate(void *data, int row, int column)
{
    (void)data;
    place(row, column);
}

static int cols(void *data)
{
    (void)data;
    return console_out ? COLS : 0;
}

static void cls(void *data)
{
    (void)data;
    if (console_out)
        put("\x1b[2J", 4);
    place(1, 1);
}

/* ---- keys --------------------------------------------------------------- */

static struct reader in;
static int input_ended;

static int keys[32];            /* pressed, but not asked for yet */
static int key_count;

/* A byte that is there already, or comes within so many ticks; or -1. */
static int next_byte(unsigned wait)
{
    if (in.pos == in.len && (input_ended || waitkey(wait) <= 0))
        return -1;
    int c = read_byte(&in);
    input_ended = c < 0;
    return c;
}

/* What comes after ESC, if that wasn't the key of this name. */
static int special_key(void)
{
    int c = next_byte(3), number = 0;
    if (c < 0)
        return 27;
    if (c != '[' && c != 'O')
        return c;
    while ((c = next_byte(3)) >= '0' && c <= '9')
        number = number * 10 + c - '0';
    while (c >= ' ' && c < '@')         /* Shift and the like */
        c = next_byte(3);
    switch (c) {
    case 'A': return BASIC_UP;
    case 'B': return BASIC_DOWN;
    case 'C': return BASIC_RIGHT;
    case 'D': return BASIC_LEFT;
    case 'H': return BASIC_HOME;
    case 'F': return BASIC_END;
    case '~':
        return number == 3 ? BASIC_DELETE : number == 5 ? BASIC_PAGE_UP :
               number == 6 ? BASIC_PAGE_DOWN : 0;
    }
    return 0;
}

/* The next key, or 0 if there is none. */
static int read_key(void)
{
    int c = next_byte(0), n = 1;
    char text[4];
    uint32_t code;
    if (c < 0)
        return 0;
    if (c == 27 && console_in)
        return special_key();
    text[0] = (char)c;
    for (int rest = utf8_rest((unsigned char)c); rest > 0; rest--)
        text[n++] = (char)next_byte(3);
    return utf8_get(text, (uint32_t)n, &code) ? (int)code : 0;
}

/* If the output goes into a pipe, the keys are for the program behind that, or
 * nobody reads it. */
static int key(void *data)
{
    int next;
    (void)data;
    if (!console_in)
        return read_key();
    if (!console_out)
        return 0;
    if (!raw) {
        flush();
        raw = conmode(2) == 0;  /* not in the background: there are none */
    }
    /* A key that is held down can come faster than the program asks for it:
     * then it shouldn't have to go on with it for long. */
    while (raw && (next = read_key()))
        if (key_count < (int)(sizeof(keys) / sizeof(keys[0])))
            keys[key_count++] = next;
    if (!key_count)
        return 0;
    int first = keys[0];
    memmove(keys, keys + 1, (size_t)--key_count * sizeof(keys[0]));
    return first;
}

/* ---- time and sound ----------------------------------------------------- */

static unsigned now_ticks(void *data)
{
    (void)data;
    return ticks();
}

static void now(void *data, struct basic_time *t)
{
    struct machine m;
    (void)data;
    if (machine_info(&m) == 0)
        *t = (struct basic_time){
            m.year, m.month, m.day, m.hour, m.minute, m.second
        };
}

static void sound(void *data, unsigned hz)
{
    (void)data;
    tone(hz);                   /* in the background nothing is heard */
}

static void wait_until(unsigned time)
{
    flush();
    int left = (int)(time - ticks());
    if (left > 0)
        sleep((unsigned)left);
}

/* ---- files -------------------------------------------------------------- */

/* A name leads there from the current directory, as for all programs. If the
 * kernel has something to say, that comes behind what is printed. */

static int exists(void *data, const char *name)
{
    (void)data;
    flush();
    return disk_exists(name);
}

static const char *read_file(void *data, const char *name, struct basic *b)
{
    (void)data;
    flush();
    return disk_read(name, name, b);
}

static const char *write_file(void *data, const char *name, const char *bytes,
                              int n, int add)
{
    (void)data;
    flush();
    return disk_write(name, name, bytes, n, add);
}

static const char *remove_file(void *data, const char *name)
{
    (void)data;
    flush();
    return disk_remove(name, name);
}

/* ---- the program -------------------------------------------------------- */

/* All of a file, with a NUL behind it. */
static char *load(const char *path, int *size)
{
    int fd = open(path, O_RDONLY), room = 0, n = 1;
    char *text = 0;
    *size = 0;
    if (fd < 0)
        return 0;
    while (n > 0) {
        if (*size + 4096 >= room) {
            char *more = realloc(text, (size_t)(room = room * 2 + 8192));
            if (!more) {
                fdprintf(2, "basic: not enough memory\n");
                free(text);
                return 0;
            }
            text = more;
        }
        n = read(fd, text + *size, 4096);
        *size += n > 0 ? n : 0;
    }
    close(fd);
    text[*size] = '\0';
    return n < 0 ? free(text), (char *)0 : text;
}

/* A line for INPUT, from the console with echo. */
static void answer(struct basic *b)
{
    flush();
    if (raw) {                  /* the line has nothing to do with the game */
        while (next_byte(0) >= 0)
            ;
        conmode(0);
        raw = key_count = 0;
    }
    char *line = input_ended ? 0 : read_line(&in);
    if (in.failed) {            /* a part of a line is no answer */
        free(line);
        line = 0;
    }
    int n = line ? (int)strlen(line) : 0;
    if (n && line[n - 1] == '\r')
        n--;
    if (!line || !console_in || !console_out)
        put("\n", 1);           /* nobody has pressed Enter there */
    in_line = 0;
    basic_answer(b, line, n);
    free(line);
}

int main(const char *args)
{
    static const struct basic_host host = {
        .memory = 1u << 30,     /* whatever there is */
        .print = print, .cls = cls, .locate = locate, .cols = cols,
        .ticks = now_ticks, .now = now, .key = key, .tone = sound,
        .exists = exists, .read = read_file, .write = write_file,
        .remove = remove_file,
    };
    char path[ARGS_MAX], none;
    const char *rest = next_word(args, path, sizeof(path));
    if (!rest || *rest || !*path || *path == '-') {
        fdprintf(2, "usage: basic <file>   (a program in BASIC)\n");
        return 1;
    }

    /* Only the console can be read as well as written. */
    console_in = write(0, "", 0) == 0;
    console_out = read(1, &none, 0) == 0;
    reader_init(&in, 0);

    int size, state;
    char *text = load(path, &size);
    if (!text)
        return end_output(0);
    struct basic *b = basic_new(&host, text, size);
    free(text);
    if (!b) {
        fdprintf(2, "basic: not enough memory\n");
        return end_output(0);
    }

    while ((state = basic_run(b, 5000)) < BASIC_ENDED) {
        if (state == BASIC_WAITS)
            wait_until(basic_wake(b));
        else if (state == BASIC_ASKS)
            answer(b);
        else if (ticks() - out_time >= TICK_MOST)
            flush();
    }
    flush();
    if (state == BASIC_MISTAKE) {
        if (raw)
            conmode(0);
        fdprintf(2, "%s%s\n", console_out && in_line ? "\n" : "",
                 basic_mistake(b));
        if (in.failed)
            discard(1);
        return 1;
    }
    basic_free(b);
    return end_output(!in.failed);
}
