#include "lib.h"
#include "http.h"
#include "tls/tls.h"

/*
 * tls [-n N] [-w N] [-r N] [-m N] [-c N] [-t] [-e] [-k] HOST:PORT...
 *     Ask these for "/", all of them at once, and show what comes: how much,
 *     and a sum of it.
 *     -n  read at most N bytes at a time, and write so many
 *     -w  give up when nothing has come for N ticks
 *     -r  do all of it so many times, and show the last
 *     -m  with only N KB of memory, as if others had taken all of the rest
 *     -c  close the first one after N calls and begin once more, then after
 *         2 N calls, and so on, until it comes to its end before that
 *     -t  how long it takes: until the question could be sent, the longest
 *         call, all of it; and how much memory
 *     -e  show the text itself, for one server
 *     -k  say when it listens to keys: 1 closes the first of them, whatever it
 *         is doing then, and so on
 *     At the end, show if something is left of them all.
 */

#define MANY 9

static struct one {
    int sock;
    struct tls *t;              /* null: it is still calling, or over */
    char host[HOST_MAX];
    unsigned ip, port;
    char question[HOST_MAX + 64];
    int sent;
    unsigned bytes, sum;
} all[MANY];

static int size = 4096, patience, rounds = 1, room = -1, times, echo, keys;
static int every, calls, limit; /* for -c */
static unsigned long long start, longest, greeting;
static char buf[65536];

static unsigned long long clock(void)
{
    unsigned low, high;
    __asm__ volatile ("rdtsc" : "=a"(low), "=d"(high));
    return (unsigned long long)high << 32 | low;
}

/* Take all memory but so much. Returns the first of the blocks: each has the
 * address of the next one. */
static void *take_all(int leave)
{
    void **first = 0, **block, *kept = malloc((size_t)leave);
    for (size_t n = 65536; n >= 16; n /= 2)
        while ((block = malloc(n))) {
            *block = first;
            first = block;
        }
    free(kept);
    return first;
}

static void give_back(void **block)
{
    while (block) {
        void **next = *block;
        free(block);
        block = next;
    }
}

/* What the clock counts in a millisecond. */
static unsigned speed(void)
{
    unsigned t = ticks();
    while (ticks() == t)
        ;
    unsigned long long from = clock();
    while (ticks() < t + 21)
        ;
    /* There is no division of 64 bits: that is good for up to 20 GHz. */
    return (unsigned)(clock() - from) / 200;
}

static char *top(void)
{
    free(malloc(100000));       /* so much is given back to the kernel */
    return sbrk(0);
}

static int lowest(void)
{
    int fd = open("/hello.txt", O_RDONLY);
    close(fd);
    return fd;
}

static int port_of(char *host)
{
    char *colon = strchr(host, ':');
    if (!colon)
        return 0;
    *colon = '\0';
    return parse_count(colon + 1);
}

static void hang_up(int i)
{
    struct one *o = &all[i];
    tls_close(o->t);
    if (o->sock >= 0)
        close(o->sock);
    o->t = 0;
    o->sock = -1;
}

static void end(int i, const char *why)
{
    struct one *o = &all[i];
    if (rounds == 1)
        printf("%s%d: %u bytes, sum %u, %s\n", echo ? "\n" : "", i + 1,
               o->bytes, o->sum, why);
    hang_up(i);
}

/* Go on with one of them. Returns what to wait for, or TLS_BUSY. */
static unsigned step(int i)
{
    static const char *const kinds[] = { "", "broken", "cut", "unproven",
                                         "foreign" };
    struct one *o = &all[i];
    char why[300];
    if (!o->t) {
        if (net_wait(CAN_WRITE(o->sock), 0) <= 0)
            return CAN_WRITE(o->sock);
        o->t = tls_open(o->sock, o->host);
        if (!o->t) {
            end(i, "no memory");
            return TLS_BUSY;
        }
    }
    int left = (int)strlen(o->question) - o->sent, n;
    unsigned long long from = clock();
    if (left)
        n = tls_write(o->t, o->question + o->sent, left < size ? left : size);
    else
        n = tls_read(o->t, buf, size);
    unsigned long long took = clock() - from;
    if (took > longest)
        longest = took;
    if (n == TLS_LATER) {
        if (patience && ticks() - tls_heard(o->t) > (unsigned)patience) {
            end(i, "no answer");
            return TLS_BUSY;
        }
        return tls_wants(o->t);
    }
    if (n < 0) {
        snprintf(why, sizeof(why), "%s: %s", kinds[tls_trouble(o->t)],
                 tls_error(o->t));
        end(i, why);
    } else if (left) {
        if (!o->sent)
            greeting = clock() - start;
        o->sent += n;
    } else if (n == 0) {
        end(i, "end");
    } else {
        for (int k = 0; k < n; k++)
            o->sum = (o->sum * 31 + (unsigned char)buf[k]) & 0xFFFFFF;
        o->bytes += (unsigned)n;
        if (echo)
            write(1, buf, n);
    }
    return TLS_BUSY;
}

static void begin_one(int i)
{
    struct one *o = &all[i];
    o->sent = 0;
    o->bytes = o->sum = 0;
    o->sock = net_begin(o->ip, o->port);
    if (o->sock < 0)
        printf("%d: %s\n", i + 1, net_error(o->sock));
}

/* Open all of them. */
static void begin(int count)
{
    for (int i = 0; i < count; i++)
        begin_one(i);
    longest = 0;
    start = clock();
}

int main(const char *args)
{
    char word[ARGS_MAX];
    int count = 0;

    for (;;) {
        args = next_word(args, word, sizeof(word));
        if (word[0] != '-')
            break;
        if (word[1] == 't') {
            times = 1;
        } else if (word[1] == 'e') {
            echo = 1;
        } else if (word[1] == 'k') {
            keys = 1;
        } else {
            char option = word[1];
            args = next_word(args, word, sizeof(word));
            *(option == 'n' ? &size : option == 'r' ? &rounds :
              option == 'm' ? &room : option == 'c' ? &every :
              &patience) = parse_count(word);
        }
    }
    int rc = net_start();
    unsigned per_ms = times ? speed() : 1;
    char *before = top(), *most = before;
    int fd = lowest();
    for (; *word && rc == 0 && count < MANY; count++) {
        struct one *o = &all[count];
        o->port = (unsigned)port_of(word);
        memcpy(o->host, word, strlen(word) + 1);
        snprintf(o->question, sizeof(o->question),
                 "GET / HTTP/1.1\r\nHost: %s\r\n\r\n", o->host);
        rc = net_lookup(o->host, &o->ip);
        args = next_word(args, word, sizeof(word));
    }
    if (rc < 0) {
        printf("%s\n", net_error(rc));
        return 1;
    }

    void *taken = room < 0 ? 0 : take_all(room * 1024 + 1);
    if (keys) {
        conmode(2);             /* each at once */
        printf("ready\n");
    }
    begin(count);
    for (;;) {
        unsigned want = 0;
        int open = 0;
        for (int i = 0; i < count; i++)
            if (all[i].sock >= 0) {
                want |= step(i);
                open++;
            }
        if (every && all[0].sock >= 0 && ++calls > limit) {
            hang_up(0);
            begin_one(0);
            limit += every;
            calls = 0;
        }
        if ((char *)sbrk(0) > most)
            most = sbrk(0);
        if (open && !(want & TLS_BUSY))
            net_wait(want, 10);
        if (keys && waitkey(0) > 0) {
            int i = getc() - '1';
            if (i >= 0 && i < count && all[i].sock >= 0)
                end(i, "closed");
        }
        if (!open) {
            if (rounds == 1)
                break;
            rounds--;
            begin(count);
        }
    }
    if (keys)
        conmode(0);
    give_back(taken);
    if (times) {
        unsigned long long took = clock() - start;
        /* In units that fit: a TSC of 20 GHz and 100 seconds. */
        printf("greeting %u ms, longest call %u us, all %u ms, %d KB\n",
               (unsigned)(greeting >> 10) / (per_ms >> 10),
               (unsigned)longest / (per_ms / 1000),
               (unsigned)(took >> 10) / (per_ms >> 10),
               (int)(most - before) / 1024);
    }
    printf("left over: %d files, %d bytes\n", lowest() - fd,
           (int)(top() - before));
    return 0;
}
