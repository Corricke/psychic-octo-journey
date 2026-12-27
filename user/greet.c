#include "lib.h"

/* Reads a line of input and greets back. */

int main(const char *args)
{
    (void)args;

    /* On the console, reading a line includes echo and backspace. */
    struct reader in;
    reader_init(&in, 0);
    puts("What is your name? ");
    char *name = read_line(&in);
    if (!name) {
        puts("\nNo name? Goodbye, then.\n");
        return 0;
    }

    size_t len = strlen(name);
    if (len && name[len - 1] == '\r')
        name[len - 1] = '\0';
    printf("Hello, %s! Greetings from user space.\n",
           *name ? name : "mystery guest");
    return 0;
}
