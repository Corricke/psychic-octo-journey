#include "lib.h"
#include "inet.h"

/* tcp HOST PORT STEPS, or tcp listen PORT STEPS: does with a connection what
 * the test says. After tcp begin HOST PORT, nobody has answered yet when it
 * takes the first step. The steps are:
 *   w1000  write that many bytes, a pattern
 *   r100   read once, up to that many bytes, and show them
 *   a      read all there is and add it up
 *   s50    sleep for that many ticks
 *   k      wait for a key
 *   b      begin another one, and go on with that
 *   p50    can something be read within so many ticks?
 *   o50    can something be written within so many ticks?
 *   c      close it
 *   n      take the next connection (after listen)
 *   t      the same, but don't wait for one, and else keep the last
 *   x      compute forever
 *   f      do something forbidden, and be killed
 */

static char buf[65536];

static int number(const char *s)
{
    int n = 0;
    while (*s >= '0' && *s <= '9')
        n = n * 10 + (*s++ - '0');
    return n;
}

static int next_call(int listener)
{
    unsigned from;
    int fd;
    do
        net_wait(CAN_READ(listener), 1000);
    while ((fd = net_accept(listener, &from)) == NET_NOT_YET);
    return fd;
}

int main(const char *args)
{
    char word[ARGS_MAX], port[8];
    unsigned ip, from;
    int listener = -1, fd = -1;

    args = next_word(args, word, sizeof(word));
    int begin = strcmp(word, "begin") == 0;
    if (begin)
        args = next_word(args, word, sizeof(word));
    args = next_word(args, port, sizeof(port));
    int rc = net_start();
    if (rc == 0 && strcmp(word, "listen") == 0) {
        rc = listener = net_listen((unsigned)number(port));
        if (rc >= 0) {
            printf("listening\n");
            rc = fd = next_call(listener);
        }
    } else if (rc == 0 && (rc = net_lookup(word, &ip)) == 0) {
        rc = fd = begin ? net_begin(ip, (unsigned)number(port))
                        : net_connect(ip, (unsigned)number(port));
    }
    if (rc < 0) {
        printf("tcp: %s\n", net_error(rc));
        return 1;
    }
    printf("%s\n", begin ? "begun" : "connected");

    while (*args) {
        args = next_word(args, word, sizeof(word));
        int n = number(word + 1), done = 0, sum = 0;
        switch (word[0]) {
        case 'w':
            while (done < n && rc >= 0) {
                int part = n - done < 65536 ? n - done : 65536;
                for (int i = 0; i < part; i++)
                    buf[i] = (char)((done + i) % 251);
                rc = write(fd, buf, part);
                done += part;
            }
            if (rc < 0)
                printf("write: %s\n", net_error(rc));
            else
                printf("wrote %d\n", n);
            break;
        case 'r':
            rc = read(fd, buf, n);
            if (rc < 0)
                printf("read: %s\n", net_error(rc));
            else {
                buf[rc] = '\0';
                printf("read %d: %s\n", rc, buf);
            }
            break;
        case 'a':
            while ((rc = read(fd, buf, sizeof(buf))) > 0) {
                for (int i = 0; i < rc; i++)
                    sum = (sum * 31 + (unsigned char)buf[i]) & 0xFFFFFF;
                done += rc;
            }
            printf("%d bytes, sum %d, %s\n", done, sum,
                   rc ? net_error(rc) : "end");
            break;
        case 's':
            net_wait(0, (unsigned)n);
            printf("slept\n");
            break;
        case 'k':
            getc();
            printf("go on\n");
            break;
        case 'b':
            rc = net_begin(ip, (unsigned)number(port));
            if (rc >= 0)
                fd = rc;
            printf("%s\n", rc < 0 ? net_error(rc) : "begun");
            break;
        case 'p':
            rc = net_wait(CAN_READ(fd), (unsigned)n);
            printf("%s\n", rc < 0 ? "failed" : rc ? "ready" : "nothing");
            break;
        case 'o':
            rc = net_wait(CAN_WRITE(fd), (unsigned)n);
            printf("%s\n", rc < 0 ? "failed" : rc ? "open" : "not yet");
            break;
        case 'c':
            printf("closed %d\n", close(fd));
            break;
        case 'n':
        case 't':
            rc = word[0] == 'n' ? next_call(listener)
                                : net_accept(listener, &from);
            if (rc >= 0)
                fd = rc;
            printf("%s\n", rc < 0 ? net_error(rc) : "connected");
            break;
        case 'x':
            printf("computing\n");
            for (;;)
                ;
        case 'f':
            *(volatile int *)0 = 1;
        }
    }
    return 0;
}
