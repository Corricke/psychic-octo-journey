#include "lib.h"
#include "inet.h"
#include "server.h"

/* serve [port]: the files on the disk for browsers, as the window Share has
 * them. It shows who asks for what. */

#define VISITORS 5              /* two descriptors each; there are 16 */

static void answered(unsigned ip, const char *asked, const char *status)
{
    char text[16];
    printf("%s  %s  %s\n", net_text(ip, text), asked, status);
}

int main(const char *args)
{
    static const struct server_news news = { .answered = answered };
    char word[ARGS_MAX], address[48];
    unsigned port = 80;

    args = next_word(args, word, sizeof(word));
    if (args && *word) {
        port = 0;
        for (const char *s = word; *s; s++)
            port = *s >= '0' && *s <= '9' && port < 65536
                ? port * 10 + (unsigned)(*s - '0') : 65536;
    }
    if (!args || *args || !port || port > 65535) {
        fdprintf(2, "usage: serve [port]   (normally 80)\n");
        return 1;
    }

    /* If the network takes our address back, there may be a new one. */
    for (;;) {
        int rc = net_start();
        if (rc == 0)
            rc = server_open(port, VISITORS, &news);
        if (rc < 0) {
            fdprintf(2, "serve: %s\n", net_error(rc));
            return 1;
        }
        server_address(address, port);
        /* conmode says whether we are in front, where the keys go. */
        printf("the files are at %s now, until you %s\n", address,
               conmode(0) < 0 ? "stop serve with kill" : "press Ctrl-C");
        do
            rc = server_step(SECOND);
        while (rc >= 0);
        server_close();
        fdprintf(2, "serve: %s\n", net_error(rc));
        if (rc != NET_LOST)
            return 1;
    }
}
