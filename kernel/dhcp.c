#include "net.h"
#include "nic.h"
#include "random.h"
#include "string.h"
#include "task.h"
#include "timer.h"

/*
 * DHCP: asks the network which address we may use. It starts with the first
 * use of the network. Whoever needs the address sleeps on &state; the
 * network's task does the rest, and extends the lease in time.
 */

#define SECOND      TIMER_HZ
#define LINK_WAIT   (4 * SECOND)    /* real cards need two or three */
#define OFFER_WAIT  (6 * SECOND)    /* a server may try the address first */
#define ACK_WAIT    (10 * SECOND)   /* both together */
#define LEASE_MIN   10          /* seconds: nobody means less than that */
#define LEASE_MAX   (1u << 24)      /* that many still fit in ticks */

enum message { DISCOVER = 1, OFFER, REQUEST, DECLINE, ACK, NAK };

static enum {
    OFF,
    NO_LINK,                    /* waiting for the cable */
    LOOKING,                    /* DISCOVER sent */
    ASKING,                     /* REQUEST sent */
    BOUND,
    EXTENDING,                  /* and asking for more time */
} state;

static int error;               /* why it is OFF, */
static uint32_t ended;          /* and since when */
static uint32_t began;          /* when we began to wait or to ask */
static uint32_t next_try;       /* when to ask again */
static int asked;               /* already, in this state */
static uint32_t id;             /* of our question */
static uint32_t offered, server;
static uint32_t bound;          /* when we got the lease, */
static uint32_t lease;          /* and for how many seconds */

static uint8_t *option(uint8_t *p, uint8_t code, uint32_t value)
{
    *p++ = code;
    *p++ = 4;
    put32(p, value);
    return p + 4;
}

static void send(enum message type)
{
    uint8_t *start = ip_data() + 8, *p = start;
    struct net_info info;
    int extend = state == EXTENDING;

    net_get_info(&info);
    memset(p, 0, 300);          /* some servers want at least that */
    p[0] = 1;                   /* a question, */
    p[1] = 1;                   /* from an Ethernet card */
    p[2] = 6;
    put32(p + 4, id);
    put16(p + 8, (timer_ticks() - began) / SECOND);
    put32(p + 12, extend ? net.ip : 0);
    memcpy(p + 28, info.mac, 6);
    put32(p + 236, 0x63825363);
    p += 240;
    *p++ = 53;
    *p++ = 1;
    *p++ = (uint8_t)type;
    if (type == REQUEST && !extend) {
        p = option(p, 50, offered);
        p = option(p, 54, server);
    }
    *p++ = 55;                  /* what we would like to know: */
    *p++ = 3;
    *p++ = 1;                   /* the mask, the gateway, */
    *p++ = 3;
    *p++ = 6;                   /* and the name servers */
    *p = 255;

    /* The server we know, until it hasn't answered for too long. */
    uint32_t late = lease / 8 * 7 * SECOND;
    udp_send(extend && timer_ticks() - bound < late ? server : IP_BROADCAST,
             68, 67, 300);
}

static void enter(int new_state)
{
    state = new_state;
    next_try = timer_ticks();
    asked = 0;
}

static void end(int why)
{
    state = OFF;
    error = why;
    ended = timer_ticks();
    task_wakeup(&state);
}

int dhcp_up(uint32_t ticks, uint32_t since)
{
    uint32_t start = timer_ticks();
    /* Who only asks from time to time has to hear why it didn't work, or he
     * would begin again and again. */
    if (state == OFF && !ticks && error && (int32_t)(ended - since) >= 0)
        return error;
    if (state == OFF) {
        enter(NO_LINK);
        began = start;
        id = random_u32();
    }
    while (state != OFF && !net.ip) {
        int rc = task_sleep_until(&state, start, ticks);
        if (rc)
            return rc < 0 ? NET_FAILED : NET_NOT_YET;
    }
    return net.ip ? 0 : error;
}

uint32_t dhcp_lease_left(void)
{
    if (!net.ip || lease == FOREVER)
        return net.ip ? FOREVER : 0;
    uint32_t past = (timer_ticks() - bound) / SECOND;
    return past < lease ? lease - past : 0;
}

/* Called every tick. */
void dhcp_timers(void)
{
    uint32_t now = timer_ticks();
    switch (state) {
    case OFF:
        return;
    case NO_LINK:
        if (net_link()) {
            enter(LOOKING);
            began = now;
        } else if (now - began >= LINK_WAIT) {
            end(NET_NO_CABLE);
        }
        return;
    case BOUND:
        if (lease != FOREVER && now - bound >= lease / 2 * SECOND) {
            enter(EXTENDING);
            began = now;
            id = random_u32();
        }
        return;
    case EXTENDING:
        if (now - bound >= lease * SECOND) {
            net_lost();
            end(NET_LOST);
            return;
        }
        if ((int32_t)(now - next_try) < 0)
            return;
        next_try = now + (lease / 16 + 1) * SECOND;
        send(REQUEST);
        return;
    case LOOKING:
    case ASKING:
        if (now - began >= (state == LOOKING ? OFFER_WAIT : ACK_WAIT)) {
            end(NET_NO_DHCP);
        } else if ((int32_t)(now - next_try) >= 0) {
            next_try = now + (asked ? 2 * SECOND : SECOND);
            asked = 1;
            send(state == LOOKING ? DISCOVER : REQUEST);
        }
    }
}

/* The options we want to know, 0 if they weren't there. */
struct answer {
    uint32_t type, mask, gateway, dns[2], lease, server;
};

/* Returns -1 if they make no sense. */
static int read_options(const uint8_t *p, uint32_t len, struct answer *a)
{
    memset(a, 0, sizeof(*a));
    for (uint32_t i = 0; i < len && p[i] != 255; ) {
        if (p[i] == 0) {        /* just fills up space */
            i++;
            continue;
        }
        if (len - i < 2 || len - i - 2 < p[i + 1])
            return -1;
        const uint8_t *v = p + i + 2;
        uint32_t n = p[i + 1];
        if (p[i] == 53 && n == 1)
            a->type = v[0];
        else if (p[i] == 1 && n == 4)
            a->mask = get32(v);
        else if (p[i] == 3 && n >= 4)
            a->gateway = get32(v);
        else if (p[i] == 51 && n == 4)
            a->lease = get32(v);
        else if (p[i] == 54 && n == 4)
            a->server = get32(v);
        else if (p[i] == 6 && n >= 4)
            for (uint32_t k = 0; k < 2 && n >= 4 * k + 4; k++)
                a->dns[k] = get32(v + 4 * k);
        i += 2 + n;
    }
    return 0;
}

void dhcp_input(const uint8_t *p, uint32_t len)
{
    struct net_info info;
    struct answer a;

    if (len < 240 || p[0] != 2 || p[1] != 1 || p[2] != 6 ||
        get32(p + 4) != id || get32(p + 236) != 0x63825363)
        return;
    net_get_info(&info);
    if (memcmp(p + 28, info.mac, 6) != 0 ||
        read_options(p + 240, len - 240, &a) < 0)
        return;
    uint32_t ip = get32(p + 16);

    if (a.type == OFFER && state == LOOKING) {
        if (!ip_is_host(ip) || !a.server)
            return;
        offered = ip;
        server = a.server;
        enter(ASKING);
    } else if (a.type == NAK && state == ASKING &&
               (!a.server || a.server == server)) {
        enter(LOOKING);
        next_try += SECOND;     /* not again and again without a pause */
    } else if (a.type == NAK && state == EXTENDING && a.server == server) {
        bound = timer_ticks() - lease * SECOND;     /* it is over now */
    } else if (a.type == ACK && (state == ASKING || state == EXTENDING)) {
        /* One bit after the other from the top, or it isn't a mask. */
        if (!a.mask || (~a.mask & (~a.mask + 1)))
            a.mask = 0xFFFFFF00;
        if (ip != offered || (a.server && a.server != server))
            return;
        net.ip = ip;
        net.mask = a.mask;
        net.gateway = a.gateway != ip ? a.gateway : 0;
        net.dns[0] = a.dns[0];
        net.dns[1] = a.dns[1];
        bound = timer_ticks();
        lease = a.lease;
        if (lease < LEASE_MIN)
            lease = LEASE_MIN;
        else if (lease != FOREVER && lease > LEASE_MAX)
            lease = LEASE_MAX;
        enter(BOUND);
        task_wakeup(&state);
    }
}
