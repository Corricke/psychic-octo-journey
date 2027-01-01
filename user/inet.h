#ifndef USER_INET_H
#define USER_INET_H

#include "syscall.h"

/*
 * The network. An address is a number: 10.0.2.2 is 0x0A000202. Nothing is
 * sent until a program calls one of these, except net_info and net_random.
 *
 * net_connect, net_udp, net_listen and net_accept return a descriptor. A
 * connection is read and written like a file or a pipe, and closing it
 * sends the rest; read returns 0 when the other side is done. From UDP,
 * each read returns one packet. Everything returns one of these when it
 * fails, read and write too. (The numbers are in kernel/net.h, too.)
 */
#define NET_FAILED    -1        /* bad argument */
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
#define NET_NO_DNS    -14       /* these two only from net_lookup */
#define NET_NO_NAME   -15

const char *net_error(int code);        /* such as "connection refused" */

/* Get an address from the network, if we have none yet. Every program that
 * uses the network starts with this. It says what it is waiting for if that
 * takes long. */
int net_start(void);

/* Find the address of a host, which can also be given as a number, such as
 * 10.0.2.2. */
int net_lookup(const char *host, unsigned *ip);

/* The same two for a program that can't wait. NET_NOT_YET says that it should
 * ask again later: for the address of ours, always with the same `since`, which
 * is what ticks() was at the first time. */
static inline int net_ready(unsigned since)
{
    return _sys(20, 0, (int)since, 0);
}

struct net_lookup {
    unsigned char question[272];
    int len;                    /* of that; 0 when the answer is known: */
    int error;                  /* this one, */
    unsigned ip;                /* or the address if it is 0 */
    int fd;                     /* where the answer comes from, or -1 */
    int turn;                   /* servers that have been asked */
    unsigned began, asked;      /* when: all of it, and the last of them */
};
void net_lookup_begin(struct net_lookup *l, const char *host);
int net_lookup_step(struct net_lookup *l, unsigned *ip);
void net_lookup_end(struct net_lookup *l);      /* also before it's over */
/* What to wait for before the next step. If nothing comes, take it after a
 * second at most. */
unsigned net_lookup_wants(const struct net_lookup *l);

/* "10.0.2.2" in text; returns text. */
char *net_text(unsigned ip, char text[16]);
/* The other way round. 0 if it is anything else, such as a name. */
int net_address(const char *text, unsigned *ip);

struct net_info {               /* also in kernel/net.h */
    char card[32];
    unsigned char mac[6];
    unsigned char link, up;     /* a cable? an address? */
    unsigned ip, mask, gateway; /* 0 for none */
    unsigned dns[2];
    unsigned lease;             /* seconds left, or 0xFFFFFFFF: forever */
    unsigned received, sent, dropped;   /* packets */
};
/* What is known without asking anybody. */
static inline int net_info(struct net_info *i)
{
    return _sys(21, (int)i, 0, 0);
}

/* Microseconds until the reply came; waits for it for so many ticks. */
static inline int net_ping(unsigned ip, unsigned ticks)
{
    return _sys(22, (int)ip, (int)ticks, 0);
}

static inline int net_connect(unsigned ip, unsigned port)
{
    return _sys(23, (int)ip, (int)port, 0);
}
static inline int net_udp(unsigned ip, unsigned port)
{
    return _sys(24, (int)ip, (int)port, 0);
}
/* The same without waiting, or NET_NOT_YET if net_ready would say that, too. A
 * connection isn't there yet then: when CAN_WRITE says so, it is, or it has
 * failed, and write returns why. Who reads or writes before that waits. */
static inline int net_begin(unsigned ip, unsigned port)
{
    return _sys(23, (int)ip, (int)port, 1);
}
static inline int net_begin_udp(unsigned ip, unsigned port)
{
    return _sys(24, (int)ip, (int)port, 1);
}

/* Let others connect to a port, and take the next one who has. net_wait
 * tells when; if there is nobody, or not any more, net_accept returns
 * NET_NOT_YET. */
static inline int net_listen(unsigned port)
{
    return _sys(25, (int)port, 0, 0);
}
static inline int net_accept(int fd, unsigned *from)
{
    return _sys(26, fd, (int)from, 0);
}

/* Wait until one of several descriptors is ready, for so many ticks at most
 * (there are 100 in a second). Add up what to wait for: these two for each
 * of them. Returns the sum of those that are ready, or 0. (The last of the 16
 * descriptors a program can have is never one for the network: its CAN_WRITE
 * would look like an error.) */
#define CAN_READ(fd)  (1u << (fd))
#define CAN_WRITE(fd) (0x10000u << (fd))        /* 4 KiB without waiting */
static inline int net_wait(unsigned what, unsigned ticks)
{
    return _sys(27, (int)what, (int)ticks, 0);
}

/* 32 bits that nobody can guess. */
static inline unsigned net_random(void) { return (unsigned)_sys(28, 0, 0, 0); }

#endif
