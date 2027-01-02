#include "screen.h"
#include "inet.h"
#include "lib.h"

/* Calls with numbers that don't mean anything yet: see test_stable.py. With
 * "t" the time as programs get it, for test_time.py, and with a path where the
 * contents of what is in there begin, for test_check.py. */

static void call(const char *what, int n, int a, int b, int c)
{
    printf("%s: %d\n", what, _sys(n, a, b, c));
}

int main(const char *args)
{
    char text[8];
    struct machine m;
    if (*args == '/') {
        struct dir_entry e;
        unsigned pos = 0;
        while (list_dir(args, &pos, &e) > 0)
            printf("%s %u\n", e.name, e.start);
        return 0;
    }
    if (*args == 't') {
        machine_info(&m);
        printf("%d-%d%d-%d%d %d%d:%d%d:%d%d\n", m.year, m.month / 10,
               m.month % 10, m.day / 10, m.day % 10, m.hour / 10, m.hour % 10,
               m.minute / 10, m.minute % 10, m.second / 10, m.second % 10);
        return 0;
    }
    call("conmode 3", 13, 3, 0, 0);
    call("conmode -1", 13, -1, 0, 0);
    call("remove 2", 36, (int)"/keep", 2, 0);
    call("take 2", 30, 2, 0, 0);
    call("connect 2", 23, 0x0A000202, 80, 2);
    call("udp 2", 24, 0x0A000202, 80, 2);
    call("open 4", 7, (int)"/keep", 4, 0);
    call("unsaved 1", 46, 1, 0, 0);     /* it doesn't have the screen */
    call("power 3", 41, 3, 0, 0);
    call("call 47", 47, 1, 1, 1);
    call("call 0", 0, 1, 1, 1);
    call("call 17", 17, 1, 1, 1);
    call("report to nowhere", 45, 16, 100, 0);
    printf("report: %d\n", disk_report(text, sizeof(text)));
    return 0;
}
