#include "lib.h"

/*
 * grep [-i] [-v] [-n] [-c] PATTERN [FILE]: print the lines that contain
 * PATTERN, which is plain text.
 *
 * Programs get their arguments as one string, from which the shell has
 * removed the quotes. A space that belongs to the pattern must therefore
 * be marked for grep itself: "\ " is a space and "\\" a backslash.
 *
 * Finding nothing is not an error: the shell would report the exit code.
 */

#define CHUNK 4096              /* how much to grow the line at a time */

static int ignore_case, invert, numbers, count_only;

static int fd;
static char in[4096], out[4096];
static int in_pos, in_len, out_len;
static int at_end;

static void fail(const char *why)
{
    fdprintf(2, "grep: %s\n", why);
    exit(1);
}

static int usage(void)
{
    fdprintf(2,
        "usage: grep [-i] [-v] [-n] [-c] PATTERN [FILE]\n"
        "  -i ignore case   -v lines without PATTERN   -n line numbers\n"
        "  -c only count    -- end of options\n"
        "Quotes do not keep a PATTERN with spaces together. Write \"\\ \" for\n"
        "a space, and \"\\\\\" for a backslash: grep two\\ words notes.txt\n");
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
    return len ? len : -1;
}

static char fold(char c)
{
    return ignore_case && c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static int contains(const char *line, int len, const char *pattern)
{
    int want = (int)strlen(pattern);
    for (int i = 0; i + want <= len; i++) {
        int n = 0;
        while (n < want && fold(line[i + n]) == fold(pattern[n]))
            n++;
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
        else if (c == '\\' && (*args == ' ' || *args == '\\'))
            c = *args++;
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
    char word[128], pattern[128] = "", path[128] = "";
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
            fdprintf(2, "grep: if %s belongs to the pattern, type \"\\ \" "
                        "for the space before it\n", path);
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
    if (count_only) {
        put_number(found);
        put("\n", 1);
    }
    flush();
    return close(1) < 0;        /* the kernel has said why */
}
