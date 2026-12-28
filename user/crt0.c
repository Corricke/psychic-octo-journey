#include "syscall.h"

int main(const char *args);

static char argbuf[ARGS_MAX];

void _start(void)
{
    getargs(argbuf, sizeof(argbuf));
    exit(main(argbuf));
}
