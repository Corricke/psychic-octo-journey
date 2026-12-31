/* What a program has left: for those that look whether something is lost. */

/* How much memory it has, when nothing is in use. */
static char *top(void)
{
    free(malloc(100000));       /* so much is given back to the kernel */
    return sbrk(0);
}

/* The next thing that can be opened gets the lowest number that is free. */
static int lowest(void)
{
    int fd = open("/hello.txt", O_RDONLY);
    close(fd);
    return fd;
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
