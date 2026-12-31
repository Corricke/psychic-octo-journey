#ifndef NET_H
#define NET_H

#include <stdint.h>

/*
 * The network: Ethernet, ARP, IPv4, ICMP and UDP in net.c, DHCP in dhcp.c,
 * TCP in tcp.c.
 *
 * Nothing is sent, and the card is left alone, until a program calls
 * net_up. From then on a kernel task handles every packet and every timeout,
 * so that also happens while programs compute. The interrupt handler only
 * wakes that task. As the kernel isn't preemptible (see task.h), it and the
 * system calls can share all data without locks.
 *
 * Addresses and ports are in host byte order, except inside packets, which
 * are read and written with get16 and the like. What is in a packet can't
 * be trusted: check every length before looking behind it.
 */

/* What the calls below return when they fail. In user/inet.h too. */
#define NET_FAILED    -1        /* bad argument, or the task was killed */
#define NET_NO_CARD   -3
#define NET_NO_CABLE  -4
#define NET_NO_DHCP   -5        /* nobody gives us an address */
#define NET_NOT_YET   -6
#define NET_NO_ROUTE  -7        /* no way to get to that address */
#define NET_NO_ANSWER -8
#define NET_REFUSED   -9        /* nothing there that wants to talk to us */
#define NET_RESET     -10       /* the other side broke the connection */
#define NET_NO_ROOM   -11       /* out of memory, or too many of them */
#define NET_PORT_USED -12
#define NET_LOST      -13       /* we have lost our address */

/* ---- for system calls -------------------------------------------------- */

/* Bring the network up if it isn't. Gives up after so many ticks with
 * NET_NOT_YET, while the attempt goes on. Who doesn't want to wait asks again
 * later, with 0 ticks, and says since when he does: an attempt that has failed
 * since then is what he wants to know, and no reason for the next one. */
int net_up(uint32_t ticks, uint32_t since);

struct net_info {               /* also in user/inet.h */
    char card[32];
    uint8_t mac[6];
    uint8_t link, up;           /* a cable? an address? */
    uint32_t ip, mask, gateway; /* 0 for none */
    uint32_t dns[2];
    uint32_t lease;             /* seconds left, or 0xFFFFFFFF: forever */
    uint32_t received, sent, dropped;   /* frames */
};

/* What is known already: sends nothing. NET_NO_CARD, or 0. */
int net_get_info(struct net_info *info);

/* Send an ICMP echo request and wait for the reply. Returns the time that
 * took, in microseconds. */
int net_ping(uint32_t ip, uint32_t ticks);

/* Wait until some of this task's descriptors for the network are ready, or
 * for so many ticks. In `want`, bit fd asks for one that can be read
 * without waiting, and bit fd + 16 for one that 4 KiB can be written to.
 * Returns those that are ready, 0 if none was in time. */
int net_poll(uint32_t want, uint32_t ticks);

/* A descriptor for a TCP connection, a UDP port that talks to one other,
 * or a port that waits for connections. Without `wait` it returns at once:
 * NET_NOT_YET if the network isn't up, or else a connection that is still being
 * made. It can be written to when it is there, or has failed. */
struct file;
int tcp_connect(uint32_t ip, uint32_t port, int wait, struct file **f);
int tcp_listen(uint32_t port, struct file **f);
/* NET_NOT_YET if nobody has called. Even if net_poll has just said that
 * somebody did, he may have hung up again. */
int tcp_accept(struct file *listener, struct file **f, uint32_t *from);
int udp_open(uint32_t ip, uint32_t port, int wait, struct file **f);

/* ---- between the parts ------------------------------------------------- */

#define IP_BROADCAST  0xFFFFFFFFu
#define IP_HEADER     20
#define IP_DATA_MAX   (1500 - IP_HEADER)
#define UDP_DATA_MAX  (IP_DATA_MAX - 8)

#define PROTO_ICMP    1
#define PROTO_TCP     6
#define PROTO_UDP     17

/* Our side of the network; ip is 0 until we have an address. */
struct net_config {
    uint32_t ip, mask, gateway, dns[2];
};
extern struct net_config net;

static inline uint32_t get16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

static inline uint32_t get32(const uint8_t *p)
{
    return get16(p) << 16 | get16(p + 2);
}

static inline void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static inline void put32(uint8_t *p, uint32_t v)
{
    put16(p, v >> 16);
    put16(p + 2, v);
}

/* The checksum of TCP and UDP, which covers the addresses too. */
uint32_t net_checksum(uint32_t src, uint32_t dst, uint8_t proto,
                      const uint8_t *data, uint32_t len);

/* The one packet being built: where its IP data goes. It has to be sent
 * before the next one, without sleeping in between. */
uint8_t *ip_data(void);
/* Send it. -1 if it couldn't be sent right now. It is lost without a word
 * if nobody has the address; whoever waits for an answer is told later. */
int ip_send(uint32_t dst, uint8_t proto, uint32_t len);
int ip_is_host(uint32_t ip);    /* can one computer have that address? */
int ip_has_route(uint32_t dst);
uint32_t ip_next_hop(uint32_t dst);     /* itself, or the gateway, or 0 */
void ip_doubt(uint32_t dst);    /* no answers: ask for its MAC again */

int net_link(void);
void net_wake(const void *sock);        /* it can be read or written now */
/* Let the network's task look at what has come before saying that nothing
 * has. -1 if the caller was killed. */
int net_catch_up(void);

/* Our address isn't ours any longer: end everything that uses it. */
void net_lost(void);

int udp_send(uint32_t dst, uint32_t from, uint32_t to, uint32_t len);

int dhcp_up(uint32_t ticks, uint32_t since);
uint32_t dhcp_lease_left(void);
void dhcp_input(const uint8_t *p, uint32_t len);
void dhcp_timers(void);

/* p has a TCP header at its start; len counts it. */
void tcp_input(uint32_t src, const uint8_t *p, uint32_t len);
/* A router, or the computer itself, says that a packet of ours went nowhere:
 * from, to and seq were in it. */
void tcp_unreachable(uint32_t ip, uint32_t from, uint32_t to, uint32_t seq,
                     int error);
/* Nobody has the address hop, where some connections have to pass. */
void tcp_no_neighbour(uint32_t hop);
void tcp_flush(void);           /* after some packets: send what is due */
void tcp_timers(void);          /* every tick */
void tcp_lost(void);

#endif
