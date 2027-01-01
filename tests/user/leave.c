#include "lib.h"
#include "screen.h"

/* leave N: takes the computer's memory until only N KB of it are left for other
 * programs, and keeps it until it is killed. */

int main(const char *args)
{
    char number[ARGS_MAX];
    struct machine m;
    next_word(args, number, sizeof(number));
    unsigned left = (unsigned)parse_count(number);
    while (machine_info(&m) == 0 && m.memory_for_programs > left)
        if (sbrk(4096) == (void *)-1)
            break;
    printf("%u KB are left\n", m.memory_for_programs);
    for (;;)
        sleep(1000);
}
