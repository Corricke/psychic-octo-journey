#include "lib.h"
#include "inet.h"

/* ping [-n N] HOST: how long does it take to get there and back? */

#define SECOND 100              /* in ticks */

static int usage(void)
{
    fdprintf(2, "usage: ping HOST [-n N]   (N times, normally 4)\n");
    return 1;
}

static int parse_count(const char *s)
{
    int n = 0;
    if (!*s)
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        if (n < 100000000)
            n = n * 10 + (*s - '0');
    }
    return n;
}

/* Microseconds as milliseconds: programs shouldn't need an FPU for that. */
static void print_time(int us)
{
    printf("%d.%d%d ms", us / 1000, us / 100 % 10, us / 10 % 10);
}

int main(const char *args)
{
    char word[ARGS_MAX], host[ARGS_MAX] = "", text[16];
    int count = 4;

    while (*args) {
        args = next_word(args, word, sizeof(word));
        if (args && strcmp(word, "-n") == 0) {
            args = next_word(args, word, sizeof(word));
            count = parse_count(word);
        } else if (*word == '-' || *host) {
            return usage();
        } else {
            memcpy(host, word, sizeof(host));
        }
        if (!args || count < 1)
            return usage();
    }
    if (!*host)
        return usage();

    unsigned ip;
    int rc = net_start();
    if (rc == 0)
        rc = net_lookup(host, &ip);
    if (rc < 0) {
        fdprintf(2, "ping: %s: %s\n", host, net_error(rc));
        return 1;
    }

    net_text(ip, text);
    int replies = 0, best = 0, worst = 0;
    for (int i = 0; i < count; i++) {
        unsigned start = ticks();
        int us = net_ping(ip, 2 * SECOND);
        if (us == NET_FAILED)
            return 1;
        printf("%s: ", text);
        if (us < 0) {
            printf("%s\n", net_error(us));
        } else {
            print_time(us);
            printf("\n");
            best = !replies || us < best ? us : best;
            worst = us > worst ? us : worst;
            replies++;
        }
        if (us == NET_LOST || us == NET_NO_ROUTE)
            break;
        unsigned past = ticks() - start;
        if (i < count - 1 && past < SECOND)
            net_wait(0, SECOND - past);
    }
    printf("%d of %d answered", replies, count);
    if (replies) {
        printf(", ");
        print_time(best);
        printf(" to ");
        print_time(worst);
    }
    printf("\n");
    return close(1) < 0 || !replies;
}
