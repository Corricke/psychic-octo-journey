#include "lib.h"

/*
 * grep [-i] [-v] [-n] [-c] <text> [file or folder]: print the lines that
 * contain a text. In a folder, it looks into all texts there and further down,
 * and the name of the file comes before each line.
 *
 * One with spaces needs quotes, or "\ " for each space; then "\\" is
 * a backslash.
 *
 * Finding nothing is not an error: the shell would report the exit code.
 */

#define CHUNK 4096              /* how much to grow the line at a time */
#define PATHS 766               /* the longest path that the kernel takes */

static int ignore_case, invert, numbers, count_only;

static int fd;
static char in[4096], out[4096];
static int in_pos, in_len, out_len;
static int at_end, failed;

static char path[PATHS];        /* of the file, or "" */
static int in_folder;

static void fail(const char *why)
{
    fdprintf(2, "grep: %s\n", why);
    exit(end_output(0));
}

static int usage(void)
{
    fdprintf(2,
        "usage: grep [-i] [-v] [-n] [-c] <text> [file or folder]\n"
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
            if (sbrk(CHUNK) == (void *)-1) {
                if (!in_folder)
                    fail("out of memory, a line is too long");
                fdprintf(2, "grep: out of memory, a line is too long: %s\n",
                         path);
                failed = 1;
                return -1;
            }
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

static void begin_line(unsigned number)
{
    if (in_folder) {
        put(path, (int)strlen(path));
        put(":", 1);
    }
    if (number) {
        put_number(number);
        put(":", 1);
    }
}

/* All lines of what is open now. 0 if it couldn't be read to its end. */
static int search(const char *pattern)
{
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
        begin_line(numbers ? number : 0);
        put(line, len);
        put("\n", 1);
    }
    if (count_only && !failed && (found || !in_folder)) {
        begin_line(0);
        put_number(found);
        put("\n", 1);
    }
    flush();
    return !failed;
}

/* ---- folders ------------------------------------------------------------- */

static int is_dots(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* Is path a folder? What is around it tells, as the kernel would complain
 * about a file. */
static int is_folder(void)
{
    static struct dir_entry e;
    char *name = last_name(path), c = *name;
    int length = (int)strlen(name), found = 0, was = ignore_case;
    unsigned pos = 0;
    if (!c || is_dots(name))
        return 1;
    ignore_case = 1;
    while (!found) {
        *name = '\0';
        int got = list_dir(*path ? path : ".", &pos, &e);
        *name = c;
        if (got < 0)
            exit(end_output(0));        /* the kernel has said why */
        if (!got)
            break;
        found = (int)strlen(e.name) == length &&
                contains(e.name, length, name);
    }
    ignore_case = was;
    return found && e.is_dir;
}

/* Programs and pictures have no lines for anybody: they are passed over. */
static int is_text(void)
{
    in_len = read(fd, in, sizeof(in));
    for (int i = 0; i < in_len; i++)
        if (!in[i])
            return 0;
    failed = in_len < 0;
    at_end = in_len <= 0;
    return 1;
}

/* The file that path leads to. */
static int search_file(const char *pattern)
{
    in_pos = in_len = at_end = failed = 0;
    fd = open(path, O_RDONLY);
    int ok = fd >= 0;
    if (ok && is_text())
        ok = search(pattern);
    if (fd >= 0)
        close(fd);
    return ok;
}

/* All that is in the folder, and in those in there. No function calls itself
 * for that, as the stack is small. */
static int search_folder(const char *pattern)
{
    static struct dir_entry e;
    static unsigned pos[PATHS / 2];     /* where to go on, at each depth */
    static int length[PATHS / 2];       /* of the path of that folder */
    int depth = 0, ok = 1, got;
    size_t n = strlen(path);
    if (path[n - 1] != '/')
        path[n++] = '/';
    length[0] = (int)n;
    while (depth >= 0) {
        n = (size_t)length[depth];
        path[n] = '\0';
        got = list_dir(path, &pos[depth], &e);
        if (got <= 0) {
            ok = ok && !got;
            depth--;
        } else if (is_dots(e.name)) {
            continue;
        } else if (n + strlen(e.name) + 2 > sizeof(path)) {
            fdprintf(2, "grep: path too long: %s%s\n", path, e.name);
            ok = 0;
        } else {
            snprintf(path + n, sizeof(path) - n, "%s%s", e.name,
                     e.is_dir ? "/" : "");
            if (e.is_dir) {
                pos[++depth] = 0;
                length[depth] = (int)strlen(path);
            } else {
                ok = search_file(pattern) && ok;
            }
        }
    }
    return ok;
}

int main(const char *args)
{
    char word[ARGS_MAX], pattern[ARGS_MAX] = "";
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
            memcpy(path, word, sizeof(word));
        } else {
            return usage();
        }
    }
    if (!*pattern)
        return usage();

    if (*path && is_folder()) {
        in_folder = 1;
        return end_output(search_folder(pattern));
    }
    fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0) {
        /* With input from a pipe or a file (which can't be written to),
         * this was hardly meant to be a file name. */
        if (write(0, "", 0) < 0)
            fdprintf(2, "grep: if %s belongs to the pattern, put that in "
                        "quotes\n", path);
        return end_output(0);
    }

    return end_output(search(pattern));
}
