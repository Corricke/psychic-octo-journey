#include "lib.h"
#include "basic/basic.h"
#include "basic/disk.h"

/* shapes <file> [steps] [KB]: a host for BASIC whose picture consists of
 * words. It gives a program so many steps at a time and so much memory. Time
 * goes on only while the program waits. */

static unsigned time;

static void print(void *data, const char *text, int n)
{
    (void)data;
    write(1, text, n);
}

static void cls(void *data)
{
    (void)data;
    printf("cls\n");
}

static void locate(void *data, int row, int column)
{
    (void)data;
    printf("locate %d %d\n", row, column);
}

static int cols(void *data)
{
    (void)data;
    return 0;
}

static unsigned now_ticks(void *data)
{
    (void)data;
    return time;
}

static void now(void *data, struct basic_time *t)
{
    (void)data;
    *t = (struct basic_time){ 2026, 1, 2, 3, 4, 5 };
}

static int key(void *data)
{
    static const int keys[] = { 'a', 0, BASIC_UP, 0x20AC, '\n' };
    static unsigned i;
    (void)data;
    return i < sizeof(keys) / sizeof(keys[0]) ? keys[i++] : 0;
}

static void sound(void *data, unsigned hz)
{
    (void)data;
    printf("tone %u\n", hz);
}

static int exists(void *data, const char *name)
{
    (void)data;
    printf("exists %s\n", name);
    return disk_exists(name);
}

static const char *read_file(void *data, const char *name, struct basic *b)
{
    (void)data;
    printf("read %s\n", name);
    return disk_read(name, name, b);
}

static const char *write_file(void *data, const char *name, const char *bytes,
                              int n, int add)
{
    (void)data;
    printf("%s %s %d\n", !bytes ? "try" : add ? "add" : "write", name, n);
    return disk_write(name, name, bytes, n, add);
}

static const char *remove_file(void *data, const char *name)
{
    (void)data;
    printf("remove %s\n", name);
    return disk_remove(name, name);
}

static const char *window(void *data, int w, int h)
{
    (void)data;
    printf("window %d %d\n", w, h);
    return w == 100 ? "5 there is no window of 100 dots." : 0;
}

static const char *draw(void *data, const struct basic_shape *s)
{
    static const char *const kinds[] = {
        "line", "box", "fillbox", "oval", "filloval", "paint", "text",
        "picture"
    };
    (void)data;
    printf("%s %d %d", kinds[s->kind], s->x, s->y);
    if (s->kind == BASIC_LINE)
        printf(" %d %d", s->x2, s->y2);
    if (s->kind >= BASIC_BOX && s->kind <= BASIC_FILLOVAL)
        printf(" %d %d", s->w, s->h);
    if (s->kind >= BASIC_TEXT)
        printf(" [%s] %d %d", s->text, s->n, s->large);
    printf(" color %d pen %d\n", s->color, s->pen);
    return s->kind == BASIC_PICTURE && s->text[0] == '?' ?
        "53 there is no such picture." : 0;
}

static int point(void *data, int x, int y)
{
    (void)data;
    return (x + y) & 1;
}

static int mouse(void *data, int what)
{
    static int looks;
    (void)data;
    return what == BASIC_X ? 10 : what == BASIC_Y ? 20 : looks++ == 0;
}

int main(const char *args)
{
    static char text[40000];
    struct basic_host host = {
        0, 1 << 20, print, cls, locate, cols, now_ticks, now, key, sound,
        exists, read_file, write_file, remove_file, window, draw, point, mouse
    };
    char path[ARGS_MAX], number[ARGS_MAX];
    int size = 0, n, state, steps = 1000;
    args = next_word(args, path, sizeof(path));
    args = next_word(args, number, sizeof(number));
    if (*number)
        steps = parse_count(number);
    if (*args)
        host.memory = (size_t)parse_count(args) * 1024;

    int fd = open(path, O_RDONLY);
    while (fd >= 0 && size < (int)sizeof(text) - 1 &&
           (n = read(fd, text + size, (int)sizeof(text) - 1 - size)) > 0)
        size += n;
    struct basic *b = basic_new(&host, text, size);
    if (!b)
        return 2;
    while ((state = basic_run(b, steps)) < BASIC_ASKS)
        if (state == BASIC_WAITS)
            time = basic_wake(b);
    if (state == BASIC_MISTAKE)
        printf("%d %s\n", basic_line(b), basic_mistake(b));
    basic_free(b);
    return state != BASIC_ENDED;
}
