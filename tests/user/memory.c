#include "lib.h"
#include "screen.h"

/* Exercises malloc with a changing set of blocks, each filled with its
 * own pattern, then uses up all memory and checks that it comes back, also for
 * others. */

#define N 64

static unsigned char *block[N];
static unsigned size[N];

static int intact(int i)
{
    for (unsigned k = 0; k < size[i]; k++)
        if (block[i][k] != (unsigned char)(i + k))
            return 0;
    return 1;
}

static void fill(int i)
{
    for (unsigned k = 0; k < size[i]; k++)
        block[i][k] = (unsigned char)(i + k);
}

static unsigned free_memory(void)
{
    struct machine m;
    machine_info(&m);
    return m.memory_free;
}

int main(const char *args)
{
    unsigned seed = 12345, before = free_memory();

    (void)args;
    for (int step = 0; step < 4000; step++) {
        seed = seed * 1103515245 + 12345;
        int i = (int)(seed >> 16) % N;
        unsigned want = 1 + (seed >> 8) % 3000;
        if (block[i] && !intact(i)) {
            printf("memory: block %d damaged at step %d\n", i, step);
            return 1;
        }
        if (block[i] && step % 3 == 0) {
            free(block[i]);
            block[i] = 0;
            continue;
        }
        unsigned keep = size[i] < want ? size[i] : want;
        unsigned char *p = realloc(block[i], want);
        if (!p || ((unsigned)p & 7)) {
            printf("memory: bad pointer %x at step %d\n", (unsigned)p, step);
            return 1;
        }
        if (block[i]) {
            size[i] = keep;
            block[i] = p;
            if (!intact(i)) {
                printf("memory: realloc lost data at step %d\n", step);
                return 1;
            }
        }
        block[i] = p;
        size[i] = want;
        fill(i);
    }
    for (int i = 0; i < N; i++) {
        free(block[i]);
        block[i] = 0;
    }

    unsigned total = 0;
    int n = 0;
    while (n < N && (block[n] = malloc(100000))) {
        size[n] = 100000;
        fill(n);
        total += size[n++];
    }
    for (int i = 0; i < n; i++) {
        if (!intact(i)) {
            printf("memory: big block %d damaged\n", i);
            return 1;
        }
        free(block[i]);
    }
    if (free_memory() != before) {
        printf("memory: %u KiB didn't come back\n", before - free_memory());
        return 1;
    }
    void *most = malloc(3000000);
    if (total < 3000000 || n == N || !most) {
        printf("memory: only got %u bytes\n", total);
        return 1;
    }
    free(most);

    /* A failed realloc must not keep the free space behind the block. */
    char *small = malloc(8), *hole = malloc(200000);
    if (!malloc(8))
        return 1;
    while (malloc(100000))
        ;
    free(hole);
    if (realloc(small, 300000) || !malloc(200000)) {
        puts("memory: a failed realloc took space\n");
        return 1;
    }
    puts("memory: ok\n");
    return 0;
}
