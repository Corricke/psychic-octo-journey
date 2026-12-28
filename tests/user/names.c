#include "lib.h"

/* Uses names as long as they get, which no command line has room for. */

static char name[3 * ARGS_MAX + 2];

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
    if (*args) {                /* a file that the test has made */
        int fd = open("\xF0\x9F\x90\x99 squid.txt", O_RDONLY);
        int n = read(fd, name, ARGS_MAX);
        return n < 0 || write(1, name, n) != n;
    }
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

    /* And with characters of three bytes. */
    for (int i = 0; i < 256; i++)
        memcpy(name + 3 * i, i == 254 ? "\xE2\x85\xA7" : "\xE2\x82\xAC", 3);
    check(open(name, O_WRONLY) == -1, "256 long characters are too many");
    name[3 * 255] = '\0';
    fd = open(name, O_WRONLY);
    check(fd >= 0 && write(fd, "wide", 4) == 4 && close(fd) == 0,
          "write a file with a name of 765 bytes");
    memcpy(name + 3 * 254, "\xE2\x85\xB7", 3);     /* a small VIII */
    fd = open(name, O_RDONLY);
    check(read(fd, buf, sizeof(buf)) == 4 && memcmp(buf, "wide", 4) == 0,
          "read it");
    close(fd);
    /* One that isn't there, but can't be made either. */
    check(open("no\xF0\x9F\x99\x82", O_RDONLY) == -1, "an emoji");
    check(open("no\xC3", O_WRONLY) == -1, "no UTF-8");
    printf(bad ? "names: FAILED\n" : "names: ok\n");
    return bad;
}
