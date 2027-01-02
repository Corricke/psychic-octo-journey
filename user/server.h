#ifndef USER_SERVER_H
#define USER_SERVER_H

/*
 * The files on the disk for browsers: what `serve` and the window Share have in
 * common. Anybody who can reach us can look at all of them, and put new ones
 * into one folder, but not change or replace any that is there.
 *
 * Nothing here waits, apart from server_step if it is told to, and each step
 * is short. There is only one server in a program.
 */

/* Where new files go, and nowhere else. */
#define SERVER_FOLDER "/Downloads"

/* What the program around it may want to know, as it happens. Either of these
 * can be null. */
struct server_news {
    /* Somebody has got an answer: the first line of what he has asked, without
     * anything that could harm a terminal, and the first line of that. */
    void (*answered)(unsigned ip, const char *asked, const char *status);
    /* About a file: its name, and for the two with NOT a sentence with the
     * reason, else null. */
    void (*file)(const char *name, int what, const char *why);
};
enum { IS_TAKEN, WAS_TAKEN, WAS_NOT_TAKEN, IS_COMING, HAS_COME, HAS_NOT_COME };

/* Begin, for so many visitors at the same time; the others wait for their turn.
 * The network must have an address: see net_ready. 0, or an error of inet.h. */
int server_open(unsigned port, int visitors, const struct server_news *n);
/* It uses so many descriptors at most, and now and then one more for a
 * moment. */
#define SERVER_FILES(visitors) (1 + 2 * (visitors))
/* Do a little for each visitor who is ready, or wait for one for so many ticks.
 * Returns 1, 0 if nobody was, or an error after which it has to be closed. */
int server_step(unsigned ticks);
/* Is anybody there? */
int server_is_busy(void);
/* What has only come in part is thrown away. */
void server_close(void);

/* The address for a browser. QEMU gives us 10.0.2.15, where nobody else gets,
 * and "make run" and the container have another way for that one. */
void server_address(char text[48], unsigned port);

#endif
