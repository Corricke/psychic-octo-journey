#include "lib.h"

/* hog FILE...: opens each file as often as it can, after an Enter, and keeps
 * them open. The kernel has up to 64 KB of each in its memory, so if the last
 * one is small there isn't much left of that. */

int main(const char *args)
{
    char name[ARGS_MAX];

    puts("ready\n");
    getc();
    while (*args) {
        args = next_word(args, name, sizeof(name));
        while (open(name, O_RDONLY) >= 0)
            ;
    }
    puts("full\n");
    for (;;)
        sleep(1000);
}
