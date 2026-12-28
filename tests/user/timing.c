#include "lib.h"
#include "inet.h"

/*
 * The system calls that have to do with time:
 *   s N       sleep for N ticks
 *   k N       wait up to N ticks for input, then show what there is
 *   r N       the same with the console in raw mode
 *   c N       the same after closing the input
 *   n N PORT  the same with a connection to 10.0.2.2 in place of the console
 *   t HZ N    make a tone for N ticks, and leave it on
 *   f HZ      make a tone and crash
 *   b HZ N    make a tone, read all input, and stay for N ticks
 *   w N       write a file of N KiB, which can take a while, and only then
 *             read the console, up to Ctrl-D
 *   p         print without end
 *   o N       watch the clock: how much of N ticks do others take?
 */

static unsigned number(const char **s)
{
    char word[16];
    unsigned n = 0;
    *s = next_word(*s, word, sizeof(word));
    if (word[0] == '-')
        return FOREVER;
    for (char *p = word; *p; p++)
        n = n * 10 + (unsigned)(*p - '0');
    return n;
}

int main(const char *args)
{
    char how = *args++, buf[1024];
    unsigned n = number(&args), start = ticks();

    switch (how) {
    case 's':
        sleep(n);
        printf("slept %u\n", ticks() - start);
        break;
    case 'c':
        close(0);
        /* fall through */
    case 'n':
        if (how == 'n') {
            net_start();
            close(0);
            net_connect(0x0A000202, number(&args)); /* it becomes fd 0 */
            start = ticks();
        }
        /* fall through */
    case 'r':
        conmode(how == 'r');
        /* fall through */
    case 'k': {
        fdprintf(2, "waiting\n");
        int r = waitkey(n);
        printf("waitkey %d after %u\n", r, ticks() - start);
        if (r > 0) {
            r = read(0, buf, sizeof(buf));
            printf("read %d:", r);
            for (int i = 0; i < r; i++)
                printf(" %x", (unsigned)(unsigned char)buf[i]);
            printf(" after %u\n", ticks() - start);
        }
        break;
    }
    case 't':
        printf("tone %d\n", tone(n));
        sleep(number(&args));
        printf("tone %d\n", tone(n));
        break;
    case 'b':
        printf("tone %d\n", tone(n));
        while (read(0, buf, sizeof(buf)) > 0)
            ;
        printf("read all\n");
        sleep(number(&args));
        break;
    case 'f':
        printf("tone %d\n", tone(n));
        sleep(100);
        *(volatile int *)0 = 1;
        break;
    case 'w': {
        int fd = open("/written", O_WRONLY), got = 0, sum = 0;
        conmode(1);
        while (n--)
            write(fd, buf, sizeof(buf));
        fdprintf(2, "waiting\n");
        sleep(20);              /* time to paste something */
        close(fd);              /* now it goes to the disk */
        fdprintf(2, "written\n");
        while (read(0, buf, 1) == 1 && buf[0] != 4) {
            sum = (sum * 31 + (unsigned char)buf[0]) & 0xFFFFFF;
            got++;
        }
        printf("%d bytes, sum %d, all\n", got, sum);
        break;
    }
    case 'p':
        for (;;)
            printf("%u\n", n++);
    case 'o': {
        /* A tick is ours if we can read it many times. (Once is possible
         * even if another program got it: the call before may be late.) */
        unsigned ours = 0, times = 0, last = start, now;
        while ((now = ticks()) - start < n) {
            times = now == last ? times + 1 : 0;
            ours += times == 20;
            last = now;
        }
        printf("others took %u%%\n", 100 - ours * 100 / n);
    }
    }
    return 0;
}
