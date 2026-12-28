#include "lib.h"
#include "inet.h"

/* net: show the network card and what the network has told us. */

static void show_ip(const char *what, unsigned ip)
{
    char text[16];
    printf("%s%s\n", what, ip ? net_text(ip, text) : "none");
}

int main(const char *args)
{
    struct net_info i;
    char text[16];

    if (*args) {
        fdprintf(2, "usage: net\n");
        return 1;
    }
    int rc = net_start();
    if (net_info(&i) < 0) {
        fdprintf(2, "net: %s\n", net_error(rc));
        return 1;
    }

    printf("card         %s\n", i.card);
    printf("MAC address  ");
    for (int k = 0; k < 6; k++)
        printf("%x%x%s", i.mac[k] >> 4, i.mac[k] & 15, k < 5 ? ":" : "\n");
    if (rc < 0) {
        fdprintf(2, "net: %s\n", net_error(rc));
        return 1;
    }
    if (!i.link)
        printf("cable        not connected\n");
    int bits = 0;
    while (bits < 32 && i.mask << bits)
        bits++;
    printf("address      %s/%d, ours for ", net_text(i.ip, text), bits);
    if (i.lease == 0xFFFFFFFF)
        printf("ever\n");
    else if (i.lease >= 7200)
        printf("%u hours\n", i.lease / 3600);
    else
        printf("%u minutes\n", i.lease / 60);
    show_ip("gateway      ", i.gateway);
    show_ip("name server  ", i.dns[0]);
    if (i.dns[1])
        show_ip("             ", i.dns[1]);
    printf("packets      %u received, %u sent, %u bad\n",
           i.received, i.sent, i.dropped);
    return close(1) < 0;
}
