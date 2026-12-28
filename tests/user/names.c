#include "lib.h"

/* Uses names as long as they get, which no command line has room for. */

static char name[ARGS_MAX + 2];

static int bad;

static void check(int ok, const char *what)
{
    if (!ok) {
        fdprintf(2, "names: FAILED: %s\n", what);
        bad = 1;
    }
}

int main(const char *args)
{
    (void)args;
    memset(name, 'n', ARGS_MAX);
    check(open(name, O_WRONLY) == -1, "256 characters are too many");

    name[255] = '\0';
    int fd = open(name, O_WRONLY);
    check(fd >= 0 && write(fd, "long", 4) == 4 && close(fd) == 0,
          "write a file with a name of 255");

    char buf[5];
    memset(name, 'N', 255);
    fd = open(name, O_RDONLY);
    check(read(fd, buf, sizeof(buf)) == 4 && memcmp(buf, "long", 4) == 0,
          "read it");
    close(fd);

    name[254] = '\0';
    check(open(name, O_RDONLY) == E_MISSING, "a shorter name is another one");
    check(open("/new/", O_APPEND) == -1, "no name for a file");
    printf(bad ? "names: FAILED\n" : "names: ok\n");
    return bad;
}
