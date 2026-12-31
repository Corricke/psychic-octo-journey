#include "net.h"
#include "nic.h"
#include "file.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "random.h"
#include "string.h"
#include "task.h"
#include "timer.h"

#define ETH_HEADER 14
#define TYPE_IP    0x0800
#define TYPE_ARP   0x0806

#define BATCH      32           /* packets before others get their turn */

struct net_config net;

static const struct nic *nic;
static uint32_t received, sent, dropped;

static uint8_t in[FRAME_MAX];   /* the frame being looked at */
static uint8_t out[FRAME_MAX];  /* and the one being built */

static const uint8_t broadcast_mac[6] = { 255, 255, 255, 255, 255, 255 };

/* ---- waiting ----------------------------------------------------------- */

static const char any_socket;   /* its address is what net_poll waits for */

static const char work;         /* what the network task waits for */
static int seen_all;            /* it has seen all packets there were */

/* While a program writes to the disk, nobody else runs. After that the time
 * to wait for something can be over, though it has come long ago: only the
 * network task hasn't seen it yet. Let it look before saying so. -1 if the
 * program was killed. */
int net_catch_up(void)
{
    int rc = 0;
    seen_all = !nic;
    /* If there are always more, it's a flood, and no reason to wait. */
    for (int i = 0; i < 1024 / BATCH && !seen_all && !rc; i++) {
        task_wakeup(&work);
        rc = task_sleep(&seen_all);
    }
    return rc;
}

void net_wake(const void *sock)
{
    task_wakeup(sock);
    task_wakeup(&any_socket);
}

int net_poll(uint32_t want, uint32_t ticks)
{
    struct task *t = task_current();
    uint32_t start = timer_ticks();
    int late = 0;
    if (want >> 31)
        return NET_FAILED;      /* that bit is for errors: see sys_socket */
    for (;;) {
        uint32_t ready = 0;
        for (int fd = 0; fd < TASK_FDS; fd++) {
            uint32_t bits = want >> fd & (POLL_READ | POLL_WRITE);
            if (bits && !t->fds[fd])
                return NET_FAILED;
            if (bits)
                ready |= (bits & file_ready(t->fds[fd])) << fd;
        }
        /* Who only looks comes again, and shouldn't lose his turn for that:
         * what has come so far was seen before the program could ask. */
        if (ready || late || !ticks)
            return (int)ready;
        int rc = task_sleep_until(&any_socket, start, ticks);
        if (rc > 0 && want) {
            late = 1;
            rc = net_catch_up();
        } else if (rc > 0) {
            return 0;
        }
        if (rc < 0)
            return NET_FAILED;
    }
}

/* ---- Ethernet and ARP -------------------------------------------------- */

static int transmit(uint8_t *frame, uint32_t len)
{
    for (; len < FRAME_MIN; len++)
        frame[len] = 0;         /* and not something from the last packet */
    if (nic->send(frame, len) < 0)
        return -1;
    sent++;
    return 0;
}

static void eth_header(uint8_t *frame, const uint8_t *to, uint32_t type)
{
    memcpy(frame, to, 6);
    memcpy(frame + 6, nic->mac, 6);
    put16(frame + 12, type);
}

/*
 * The neighbours we have something to say to. An entry only changes by an
 * answer to a question of ours, so nobody can take the place of another one
 * unasked.
 */
#define NEIGHBOURS  16
#define ARP_FRESH   (60 * TIMER_HZ)     /* then ask again */
#define ARP_WAIT    TIMER_HZ
#define ARP_TRIES   3

static struct neighbour {
    uint32_t ip;                /* 0: free */
    uint8_t mac[6];
    int known;
    int tries;                  /* questions without an answer so far */
    uint32_t asked, answered, used;     /* when */
    uint8_t *packet;            /* one that waits for the MAC, or 0 */
    uint32_t len;
} neighbours[NEIGHBOURS];

static void arp_send(int op, const uint8_t *mac, uint32_t ip,
                     const uint8_t *to)
{
    static uint8_t frame[FRAME_MIN];
    uint8_t *p = frame + ETH_HEADER;
    eth_header(frame, to, TYPE_ARP);
    put16(p, 1);                /* Ethernet */
    put16(p + 2, TYPE_IP);
    p[4] = 6;
    p[5] = 4;
    put16(p + 6, (uint32_t)op);
    memcpy(p + 8, nic->mac, 6);
    put32(p + 14, net.ip);
    memcpy(p + 18, mac, 6);
    put32(p + 24, ip);
    transmit(frame, ETH_HEADER + 28);
}

static void arp_ask(struct neighbour *n)
{
    static const uint8_t unknown[6];
    n->tries++;
    n->asked = timer_ticks();
    arp_send(1, unknown, n->ip, broadcast_mac);
}

static void forget(struct neighbour *n)
{
    kfree(n->packet);
    memset(n, 0, sizeof(*n));
}

static struct neighbour *find_neighbour(uint32_t ip)
{
    for (int i = 0; i < NEIGHBOURS; i++)
        if (neighbours[i].ip == ip)
            return &neighbours[i];
    return 0;
}

/* The one with that address, instead of the longest unused one if new. */
static struct neighbour *neighbour(uint32_t ip)
{
    struct neighbour *n = find_neighbour(ip), *old = &neighbours[0];
    if (n)
        return n;
    uint32_t now = timer_ticks();
    for (int i = 0; i < NEIGHBOURS; i++) {
        n = &neighbours[i];
        if (!n->ip) {
            old = n;
            break;
        }
        if (now - n->used > now - old->used)
            old = n;
    }
    forget(old);
    old->ip = ip;
    return old;
}

static void arp_input(const uint8_t *p, uint32_t len)
{
    if (len < 28 || get16(p) != 1 || get16(p + 2) != TYPE_IP ||
        p[4] != 6 || p[5] != 4) {
        dropped++;
        return;
    }
    uint32_t op = get16(p + 6), from = get32(p + 14), to = get32(p + 24);
    if (!net.ip || to != net.ip || from == net.ip || (p[8] & 1))
        return;

    /* Somebody without an address may ask if ours is still free. */
    struct neighbour *n = from ? find_neighbour(from) : 0;
    if (n && n->tries) {
        memcpy(n->mac, p + 8, 6);
        n->known = 1;
        n->tries = 0;
        n->answered = timer_ticks();
        if (n->packet) {
            memcpy(n->packet, n->mac, 6);
            transmit(n->packet, n->len);
            kfree(n->packet);
            n->packet = 0;
        }
    }
    if (op == 1)
        arp_send(2, p + 8, from, p + 8);
}

uint32_t ip_next_hop(uint32_t ip)
{
    if (!net.ip)
        return 0;
    return ((ip ^ net.ip) & net.mask) == 0 ? ip : net.gateway;
}

static void ping_unreachable(uint32_t ip, uint32_t id, uint32_t seq,
                             int error);
static void udp_unreachable(uint32_t ip, uint32_t from, uint32_t to,
                            int error);

static void arp_timers(void)
{
    uint32_t now = timer_ticks();
    for (int i = 0; i < NEIGHBOURS; i++) {
        struct neighbour *n = &neighbours[i];
        if (!n->tries || now - n->asked < ARP_WAIT)
            continue;
        if (n->tries < ARP_TRIES) {
            arp_ask(n);
            continue;
        }
        uint32_t ip = n->ip;
        forget(n);
        tcp_no_neighbour(ip);
        ping_unreachable(ip, 0, 0, NET_NO_ANSWER);
        udp_unreachable(ip, 0, 0, NET_NO_ANSWER);
    }
}

/* ---- IPv4 -------------------------------------------------------------- */

static uint32_t add_up(uint32_t sum, const uint8_t *p, uint32_t len)
{
    for (; len > 1; len -= 2, p += 2)
        sum += get16(p);
    return len ? sum + ((uint32_t)p[0] << 8) : sum;
}

/* 0 for data that has a correct checksum in it. */
static uint32_t checksum(uint32_t sum, const uint8_t *p, uint32_t len)
{
    sum = add_up(sum, p, len);
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return sum ^ 0xFFFF;
}

uint32_t net_checksum(uint32_t src, uint32_t dst, uint8_t proto,
                      const uint8_t *data, uint32_t len)
{
    uint32_t sum = (src >> 16) + (src & 0xFFFF) + (dst >> 16) +
                   (dst & 0xFFFF) + proto + len;
    return checksum(sum, data, len);
}

uint8_t *ip_data(void)
{
    return out + ETH_HEADER + IP_HEADER;
}

int ip_is_host(uint32_t ip)
{
    uint32_t first = ip >> 24;
    if (first == 0 || first == 127 || first >= 224)
        return 0;
    uint32_t host = ~net.mask;
    return !net.ip || host < 3 || ((ip ^ net.ip) & net.mask) ||
           ((ip & host) != 0 && (ip & host) != host);
}

int ip_has_route(uint32_t dst)
{
    return dst != net.ip && ip_is_host(dst) && ip_next_hop(dst);
}

int ip_send(uint32_t dst, uint8_t proto, uint32_t len)
{
    static uint16_t id;
    uint8_t *p = out + ETH_HEADER;
    if (!nic || (!net.ip && dst != IP_BROADCAST))
        return -1;
    if (!id)
        id = (uint16_t)random_u32();
    memset(p, 0, IP_HEADER);
    p[0] = 0x45;                /* version 4, and the header's length */
    put16(p + 2, IP_HEADER + len);
    put16(p + 4, id++);
    p[8] = 64;                  /* how many routers it may pass */
    p[9] = proto;
    put32(p + 12, net.ip);
    put32(p + 16, dst);
    put16(p + 10, checksum(0, p, IP_HEADER));
    len += ETH_HEADER + IP_HEADER;

    if (dst == IP_BROADCAST) {
        eth_header(out, broadcast_mac, TYPE_IP);
        return transmit(out, len);
    }
    uint32_t hop = ip_next_hop(dst);
    if (!hop)
        return -1;
    struct neighbour *n = neighbour(hop);
    n->used = timer_ticks();
    eth_header(out, n->mac, TYPE_IP);
    if (n->known) {
        int rc = transmit(out, len);
        if (!n->tries && n->used - n->answered > ARP_FRESH)
            arp_ask(n);
        return rc;
    }
    if (!n->packet && (n->packet = kmalloc(FRAME_MAX))) {
        memcpy(n->packet, out, len);
        n->len = len;
    }
    if (!n->tries)
        arp_ask(n);
    return 0;
}

void ip_doubt(uint32_t dst)
{
    struct neighbour *n = find_neighbour(ip_next_hop(dst));
    if (n && n->ip && n->known && !n->tries)
        arp_ask(n);
}

/* ---- ICMP -------------------------------------------------------------- */

#define PINGS      4            /* that can wait at the same time */
#define PING_DATA  32

static struct ping {
    uint32_t ip;                /* 0: free */
    uint32_t id, seq;
    uint32_t sent;              /* in microseconds */
    int result, done;
} pings[PINGS];

int net_ping(uint32_t ip, uint32_t ticks)
{
    static uint32_t seq;
    struct ping *g = pings;
    int rc = net_up(~0u, 0);
    if (rc < 0)
        return rc;
    if (!ip_has_route(ip))
        return NET_NO_ROUTE;
    while (g < pings + PINGS && g->ip)
        g++;
    if (g == pings + PINGS)
        return NET_NO_ROOM;

    g->ip = ip;
    g->id = random_u32() & 0xFFFF;
    g->seq = seq++ & 0xFFFF;
    g->done = 0;
    g->result = NET_NO_ANSWER;

    uint8_t *p = ip_data();
    memset(p, 0, 8);
    p[0] = 8;                   /* echo request */
    put16(p + 4, g->id);
    put16(p + 6, g->seq);
    for (uint32_t i = 0; i < PING_DATA; i++)
        p[8 + i] = (uint8_t)('a' + i % 26);
    put16(p + 2, checksum(0, p, 8 + PING_DATA));
    g->sent = timer_us();
    ip_send(ip, PROTO_ICMP, 8 + PING_DATA);

    uint32_t start = timer_ticks();
    rc = 0;
    while (!g->done && !rc)
        rc = task_sleep_until(g, start, ticks);
    if (rc > 0)
        rc = net_catch_up();
    if (rc < 0)
        g->result = NET_FAILED;
    g->ip = 0;
    return g->result;
}

static void ping_done(struct ping *g, int result)
{
    g->result = result;
    g->done = 1;
    task_wakeup(g);
}

/* For one of them, or if id and seq are 0, for all that go to or through
 * this address. */
static void ping_unreachable(uint32_t ip, uint32_t id, uint32_t seq,
                             int error)
{
    for (struct ping *g = pings; g < pings + PINGS; g++)
        if (g->ip && !g->done &&
            (id || seq ? g->ip == ip && g->id == id && g->seq == seq
                       : ip_next_hop(g->ip) == ip))
            ping_done(g, error);
}

/* A router or the host itself says that a packet of ours went nowhere. It
 * quotes the beginning of it. */
static void icmp_unreachable(uint32_t code, const uint8_t *p, uint32_t len)
{
    if (len < IP_HEADER || p[0] >> 4 != 4)
        return;
    uint32_t header = (p[0] & 15) * 4u;
    if (header < IP_HEADER || len < header + 8 || get32(p + 12) != net.ip ||
        code == 4)              /* too big for some link: they split it */
        return;
    uint32_t to = get32(p + 16);
    const uint8_t *q = p + header;
    int error = code == 2 || code == 3 ? NET_REFUSED : NET_NO_ROUTE;
    if (p[9] == PROTO_TCP)
        tcp_unreachable(to, get16(q), get16(q + 2), get32(q + 4), error);
    else if (p[9] == PROTO_UDP && get16(q))
        udp_unreachable(to, get16(q), get16(q + 2), error);
    else if (p[9] == PROTO_ICMP && q[0] == 8 && get32(q + 4))
        ping_unreachable(to, get16(q + 4), get16(q + 6), error);
}

static void icmp_input(uint32_t src, const uint8_t *p, uint32_t len)
{
    if (len < 8 || checksum(0, p, len)) {
        dropped++;
        return;
    }
    if (p[0] == 8 && p[1] == 0) {       /* a request: send it back */
        uint8_t *q = ip_data();
        memcpy(q, p, len);
        q[0] = 0;
        put16(q + 2, 0);
        put16(q + 2, checksum(0, q, len));
        ip_send(src, PROTO_ICMP, len);
    } else if (p[0] == 0) {
        for (struct ping *g = pings; g < pings + PINGS; g++)
            if (g->ip == src && !g->done && g->id == get16(p + 4) &&
                g->seq == get16(p + 6)) {
                int us = (int)(timer_us() - g->sent);
                ping_done(g, us < 0 ? 0 : us);
            }
    } else if (p[0] == 3) {
        icmp_unreachable(p[1], p + 8, len - 8);
    }
}

/* ---- UDP --------------------------------------------------------------- */

#define PORT_DHCP  68           /* ours */
#define UDP_PORTS  16           /* Web may look for nine names at once */
#define UDP_QUEUE  8192u

/* A port of ours that talks to one other. What has arrived waits in data,
 * each packet with its length in two bytes before it. */
static struct udp {
    uint32_t ip;                /* 0: free */
    uint32_t port, our_port;
    uint32_t head, tail;        /* running totals */
    int error;                  /* to report once, or 0 */
    uint8_t *data;
} udps[UDP_PORTS];

int udp_send(uint32_t dst, uint32_t from, uint32_t to, uint32_t len)
{
    uint8_t *p = ip_data();
    len += 8;
    put16(p, from);
    put16(p + 2, to);
    put16(p + 4, len);
    put16(p + 6, 0);
    uint32_t sum = net_checksum(net.ip, dst, PROTO_UDP, p, len);
    put16(p + 6, sum ? sum : 0xFFFF);   /* 0 would mean that there is none */
    return ip_send(dst, PROTO_UDP, len);
}

static void udp_input(uint32_t src, uint32_t dst, const uint8_t *p,
                      uint32_t len)
{
    if (len < 8 || get16(p + 4) < 8 || get16(p + 4) > len) {
        dropped++;
        return;
    }
    len = get16(p + 4);
    if (get16(p + 6) && net_checksum(src, dst, PROTO_UDP, p, len)) {
        dropped++;
        return;
    }
    uint32_t from = get16(p), to = get16(p + 2);
    p += 8;
    len -= 8;
    if (to == PORT_DHCP && from == 67) {
        dhcp_input(p, len);
        return;
    }
    for (struct udp *u = udps; u < udps + UDP_PORTS; u++) {
        if (u->ip != src || u->port != from || u->our_port != to ||
            dst != net.ip)
            continue;
        if (len + 2 > UDP_QUEUE - (u->head - u->tail)) {
            dropped++;
            return;
        }
        u->data[u->head++ % UDP_QUEUE] = (uint8_t)(len >> 8);
        u->data[u->head++ % UDP_QUEUE] = (uint8_t)len;
        while (len--)
            u->data[u->head++ % UDP_QUEUE] = *p++;
        net_wake(u);
        return;
    }
}

static void udp_fail(struct udp *u, int error)
{
    u->error = error;
    net_wake(u);
}

/* As for pings: one port, or all that need this neighbour. */
static void udp_unreachable(uint32_t ip, uint32_t from, uint32_t to,
                            int error)
{
    for (struct udp *u = udps; u < udps + UDP_PORTS; u++)
        if (u->ip && (from ? u->ip == ip && u->our_port == from &&
                             u->port == to
                           : ip_next_hop(u->ip) == ip))
            udp_fail(u, error);
}

/* One packet; what doesn't fit into n bytes is lost. */
static int udp_read(void *s, uint8_t *dst, uint32_t n)
{
    struct udp *u = s;
    while (u->head == u->tail && !u->error)
        if (task_sleep(u) < 0)
            return NET_FAILED;
    if (u->head == u->tail) {
        int error = u->error;
        u->error = 0;
        return error;
    }
    uint32_t len = (uint32_t)u->data[u->tail++ % UDP_QUEUE] << 8;
    len |= u->data[u->tail++ % UDP_QUEUE];
    for (uint32_t i = 0; i < len; i++, u->tail++)
        if (i < n)
            dst[i] = u->data[u->tail % UDP_QUEUE];
    return (int)(len < n ? len : n);
}

static int udp_write(void *s, const uint8_t *src, uint32_t n)
{
    struct udp *u = s;
    if (n > UDP_DATA_MAX)
        return NET_FAILED;
    if (!net.ip)
        return NET_LOST;
    memcpy(ip_data() + 8, src, n);
    udp_send(u->ip, u->our_port, u->port, n);
    return (int)n;              /* like any packet, it may get lost */
}

static uint32_t udp_ready(void *s)
{
    struct udp *u = s;
    return POLL_WRITE | (u->head != u->tail || u->error ? POLL_READ : 0);
}

static void udp_close(void *s, int abort)
{
    struct udp *u = s;
    (void)abort;
    kfree(u->data);
    memset(u, 0, sizeof(*u));
}

static const struct socket_ops udp_ops = {
    .read = udp_read, .write = udp_write, .ready = udp_ready,
    .close = udp_close,
};

int udp_open(uint32_t ip, uint32_t port, int wait, struct file **f)
{
    struct udp *u = udps;
    int rc = wait ? net_up(~0u, 0) : net.ip ? 0 : NET_NOT_YET;
    if (rc < 0)
        return rc;
    if (!ip_has_route(ip) || !port || port > 0xFFFF)
        return NET_NO_ROUTE;
    while (u < udps + UDP_PORTS && u->ip)
        u++;
    if (u == udps + UDP_PORTS || !(u->data = kmalloc(UDP_QUEUE)))
        return NET_NO_ROOM;
    *f = file_socket(&udp_ops, u);
    if (!*f) {
        udp_close(u, 0);
        return NET_NO_ROOM;
    }
again:
    u->our_port = 49152 + random_u32() % 16384;
    for (struct udp *v = udps; v < udps + UDP_PORTS; v++)
        if (v->ip && v->our_port == u->our_port)
            goto again;
    u->ip = ip;
    u->port = port;
    return 0;
}

/* ---- packets that arrive ----------------------------------------------- */

static void ip_input(const uint8_t *p, uint32_t len, int only_us)
{
    uint32_t header = len ? (p[0] & 15) * 4u : 0;
    if (len < IP_HEADER || p[0] >> 4 != 4 || header < IP_HEADER ||
        header > len || get16(p + 2) < header || get16(p + 2) > len ||
        checksum(0, p, header) ||
        (get16(p + 6) & 0x3FFF)) {      /* a fragment: no use without all */
        dropped++;
        return;
    }
    uint32_t src = get32(p + 12), dst = get32(p + 16);
    uint8_t proto = p[9];
    if (!ip_is_host(src) || src == net.ip)
        return;
    len = get16(p + 2) - header;
    p += header;

    /* A DHCP server may use the address that we don't know yet. */
    if (proto == PROTO_UDP)
        udp_input(src, dst, p, len);
    else if (!net.ip || dst != net.ip || !only_us)
        return;
    else if (proto == PROTO_ICMP)
        icmp_input(src, p, len);
    else if (proto == PROTO_TCP && net_checksum(src, dst, proto, p, len) == 0)
        tcp_input(src, p, len);
    else if (proto == PROTO_TCP)
        dropped++;
}

static void eth_input(const uint8_t *frame, uint32_t len)
{
    if (len < ETH_HEADER) {
        dropped++;
        return;
    }
    int only_us = memcmp(frame, nic->mac, 6) == 0;
    if ((!only_us && memcmp(frame, broadcast_mac, 6) != 0) || (frame[6] & 1))
        return;
    uint32_t type = get16(frame + 12);
    if (type == TYPE_ARP)
        arp_input(frame + ETH_HEADER, len - ETH_HEADER);
    else if (type == TYPE_IP)
        ip_input(frame + ETH_HEADER, len - ETH_HEADER, only_us);
}

/* ---- the task ---------------------------------------------------------- */

static void net_irq(void)
{
    static uint32_t since;
    static int strays;
    if (nic->irq_check()) {
        task_wakeup(&work);
        return;
    }
    /* Another device on the same line that nobody listens to. If it goes
     * on and on, do without the line: the task also looks every tick. */
    if (timer_ticks() != since) {
        since = timer_ticks();
        strays = 0;
    }
    if (++strays > 100)
        irq_ignore(nic->irq);
}

static void net_task(void)
{
    uint32_t last = timer_ticks();
    __asm__ volatile ("sti");
    for (;;) {
        int n = 0, len;
        while (n < BATCH && (len = nic->receive(in)) != 0) {
            n++;
            received++;
            if (len > 0)
                eth_input(in, (uint32_t)len);
            else
                dropped++;
        }
        tcp_flush();
        if (timer_ticks() != last) {
            last = timer_ticks();
            arp_timers();
            dhcp_timers();
            tcp_timers();
        }

        /* After a whole batch there are probably more packets. Let others
         * run before those, or a flood of them would stop everything. */
        uint32_t flags = irq_save();
        seen_all = n < BATCH;
        task_wakeup(&seen_all);
        if (n == BATCH) {
            schedule();
        } else {
            nic->irq_on();
            task_sleep_until(&work, timer_ticks(), 1);
        }
        irq_restore(flags);
    }
}

static int try_card(const struct pci_dev *d)
{
    if (!(nic = e1000_start(d)))
        nic = rtl8139_start(d);
    return nic != 0;
}

void net_lost(void)
{
    memset(&net, 0, sizeof(net));
    for (int i = 0; i < NEIGHBOURS; i++)
        forget(&neighbours[i]);
    for (struct ping *g = pings; g < pings + PINGS; g++)
        if (g->ip && !g->done)
            ping_done(g, NET_LOST);
    for (struct udp *u = udps; u < udps + UDP_PORTS; u++)
        if (u->ip)
            udp_fail(u, NET_LOST);
    tcp_lost();
}

int net_link(void)
{
    return nic->link();
}

int net_up(uint32_t ticks, uint32_t since)
{
    static int started;
    if (!nic)
        pci_scan(try_card);     /* again, if memory was short last time */
    if (!nic)
        return NET_NO_CARD;
    if (!started) {
        if (!task_spawn_kernel("net", net_task))
            return NET_NO_ROOM;
        started = 1;
        if (nic->irq > 4)       /* those up to 4 have other uses */
            irq_listen(nic->irq, net_irq);
    }
    return net.ip ? 0 : dhcp_up(ticks, since);
}

int net_get_info(struct net_info *info)
{
    memset(info, 0, sizeof(*info));
    if (!nic)
        return NET_NO_CARD;
    memcpy(info->card, nic->name, strlen(nic->name) + 1);
    memcpy(info->mac, nic->mac, 6);
    info->link = (uint8_t)net_link();
    info->up = net.ip != 0;
    info->ip = net.ip;
    info->mask = net.mask;
    info->gateway = net.gateway;
    memcpy(info->dns, net.dns, sizeof(info->dns));
    info->lease = dhcp_lease_left();
    info->received = received;
    info->sent = sent;
    info->dropped = dropped;
    return 0;
}
