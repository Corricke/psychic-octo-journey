#include "lib.h"

/*
 * grep [-i] [-v] [-n] [-c] <text> [file]: print the lines that contain a
 * text.
 *
 * One with spaces needs quotes, or "\ " for each space; then "\\" is
 * a backslash.
 *
 * Finding nothing is not an error: the shell would report the exit code.
 */

#define CHUNK 4096              /* how much to grow the line at a time */

static int ignore_case, invert, numbers, count_only;

static int fd;
static char in[4096], out[4096];
static int in_pos, in_len, out_len;
static int at_end, failed;

static void fail(const char *why)
{
    fdprintf(2, "grep: %s\n", why);
    exit(1);
}

static int usage(void)
{
    fdprintf(2,
        "usage: grep [-i] [-v] [-n] [-c] <text> [file]\n"
        "  -i ignore case   -v lines without the text   -n line numbers\n"
        "  -c only count    -- end of options\n"
        "Put a text with spaces in quotes, or write \"\\ \" for a space\n"
        "and \"\\\\\" for a backslash: grep 'two words' notes.txt\n");
    return 1;
}

static void flush(void)
{
    if (write(1, out, out_len) != out_len)
        fail("write error");
    out_len = 0;
}

static void put(const char *s, int len)
{
    while (len > 0) {
        int part = (int)sizeof(out) - out_len;
        if (part > len)
            part = len;
        memcpy(out + out_len, s, (size_t)part);
        out_len += part;
        s += part;
        len -= part;
        if (out_len == sizeof(out))
            flush();
    }
}

static void put_number(unsigned v)
{
    char digit = (char)('0' + v % 10);
    if (v >= 10)
        put_number(v / 10);
    put(&digit, 1);
}

static int next_byte(void)
{
    if (in_pos == in_len) {
        flush();                /* the next read may take a while */
        in_pos = 0;
        in_len = read(fd, in, sizeof(in));
        if (in_len <= 0) {
            failed = in_len < 0;
            in_len = 0;
            return -1;
        }
    }
    return (unsigned char)in[in_pos++];
}

/*
 * The next line without its newline; -1 at the end. Unlike read_line it
 * reports a lack of memory, and copes with NUL bytes. The line is all
 * there is on the heap (malloc is not used), so sbrk extends it in place.
 */
static int get_line(char **line)
{
    static char *buf;
    static int size;
    int len = 0;

    if (!buf)
        buf = sbrk(0);
    *line = buf;
    while (!at_end) {
        int c = next_byte();
        if (c == '\n')
            return len;
        if (c < 0) {
            at_end = 1;
            break;
        }
        if (len == size) {
            if (sbrk(CHUNK) == (void *)-1)
                fail("out of memory, a line is too long");
            size += CHUNK;
        }
        buf[len++] = (char)c;
    }
    return len && !failed ? len : -1;
}

/* How many bytes at a and b are the same, 0 if they differ: one, or a whole
 * character if its case is to be ignored. A capital letter has as many
 * bytes as a small one. */
static int same_part(const char *a, const char *b, int max)
{
    unsigned c, d;
    int len = ignore_case ? utf8_get(a, (unsigned)max, &c) : 0;
    if (!len || utf8_get(b, (unsigned)max, &d) != len)
        return *a == *b;
    return utf8_small(c) == utf8_small(d) ? len : 0;
}

static int contains(const char *line, int len, const char *pattern)
{
    int want = (int)strlen(pattern);
    for (int i = 0; i + want <= len; i++) {
        int n = 0, more;
        while (n < want &&
               (more = same_part(line + i + n, pattern + n, want - n)))
            n += more;
        if (n == want)
            return 1;
    }
    return 0;
}

/* next_word, but with "\ " and "\\" as described above. The shell cuts
 * spaces at the end of a command, so there "\ " arrives as a mere "\". */
static const char *next_arg(const char *args, char *word, int max)
{
    int n = 0;
    while (*args == ' ')
        args++;
    while (*args && *args != ' ') {
        char c = *args++;
        if (c == '\\' && !*args)
            c = ' ';
        else if (c == '\\' && (*args == ' ' || *args == QUOTED_SPACE ||
                                *args == '\\'))
            c = *args++;
        if (c == QUOTED_SPACE)
            c = ' ';
        if (n + 1 == max)
            return 0;
        word[n++] = c;
    }
    word[n] = '\0';
    while (*args == ' ')
        args++;
    return args;
}

/* The letters of a word like "-in". Returns -1 for an unknown one. */
static int set_options(const char *s)
{
    for (; *s; s++) {
        switch (*s) {
        case 'i': ignore_case = 1; break;
        case 'v': invert = 1; break;
        case 'n': numbers = 1; break;
        case 'c': count_only = 1; break;
        default:  return -1;
        }
    }
    return 0;
}

int main(const char *args)
{
    char word[ARGS_MAX], pattern[ARGS_MAX] = "", path[ARGS_MAX] = "";
    int options = 1;            /* until "--" */

    while (*args) {
        args = next_arg(args, word, sizeof(word));
        if (!args)
            return usage();
        if (options && strcmp(word, "--") == 0) {
            options = 0;
        } else if (options && word[0] == '-' && word[1]) {
            if (set_options(word + 1) < 0)
                return usage();
        } else if (!*pattern) {
            memcpy(pattern, word, sizeof(pattern));
        } else if (!*path) {
            memcpy(path, word, sizeof(path));
        } else {
            return usage();
        }
    }
    if (!*pattern)
        return usage();

    fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0) {
        /* With input from a pipe or a file (which can't be written to),
         * this was hardly meant to be a file name. */
        if (write(0, "", 0) < 0)
            fdprintf(2, "grep: if %s belongs to the pattern, put that in "
                        "quotes\n", path);
        return 1;
    }

    unsigned number = 0, found = 0;
    char *line;
    int len;
    while ((len = get_line(&line)) >= 0) {
        number++;
        if (contains(line, len, pattern) == invert)
            continue;
        found++;
        if (count_only)
            continue;
        if (numbers) {
            put_number(number);
            put(":", 1);
        }
        put(line, len);
        put("\n", 1);
    }
    if (count_only && !failed) {
        put_number(found);
        put("\n", 1);
    }
    flush();
    return close(1) < 0 || failed;      /* the kernel has said why */
}
