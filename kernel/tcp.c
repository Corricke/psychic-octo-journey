#include "net.h"
#include "file.h"
#include "heap.h"
#include "random.h"
#include "string.h"
#include "task.h"
#include "timer.h"

/*
 * TCP. The names of states and variables are those of RFC 9293: una is the
 * first number that the other side hasn't confirmed, nxt the next one to
 * send or to receive. All numbers wrap around, so only their differences
 * mean something.
 *
 * What waits to be sent or read is in a ring, where the place of a byte is
 * its sequence number modulo the size. So a segment that comes too early is
 * put where it belongs at once, and pieces[] says which these are.
 */

#define CONNS         48
#define WAITING       8         /* connections nobody has accepted, per port */
#define HALF_OPEN     24        /* that the caller must confirm, in all */
#define IN_SIZE       32768u    /* both must be powers of two */
#define OUT_SIZE      32768u
#define MSS           1460u     /* what fits in an Ethernet frame */
#define MSS_DEFAULT   536u
#define MSS_MIN       88u       /* some lie, to make us send tiny packets */
#define PIECES        8

#define SECOND        TIMER_HZ
#define RTO_FIRST     SECOND            /* until we know how long it takes */
#define RTO_MIN       (3 * SECOND / 10)
#define RTO_MAX       (8 * SECOND)
#define OPEN_LIMIT    (15 * SECOND)     /* for a first answer */
#define SILENCE_LIMIT (60 * SECOND)     /* or for an answer to our data */
#define CLOSE_LIMIT   (60 * SECOND)     /* after the program has left */
#define TIME_WAIT_FOR (10 * SECOND)

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };

enum state {
    FREE = 0,
    LISTEN,
    SYN_SENT,
    SYN_RCVD,
    ESTABLISHED,
    FIN_WAIT_1,                 /* we are done, they aren't */
    FIN_WAIT_2,                 /* and they know it */
    CLOSE_WAIT,                 /* they are done, we aren't */
    CLOSING,                    /* both are; they may not know it yet */
    LAST_ACK,
    TIME_WAIT,                  /* over, but they may ask again */
    DEAD,                       /* over; the program doesn't know it yet */
};

static struct conn {
    enum state state;
    int error;                  /* why it is DEAD */
    int open;                   /* a program has a descriptor for it */
    struct conn *listener;      /* where it came in, until it is accepted */
    uint32_t call;              /* a number, in the order they called */
    uint32_t ip, port, our_port;

    uint8_t *out;               /* bytes from snd_una to snd_end */
    uint32_t iss;               /* the number of our SYN */
    uint32_t snd_una, snd_nxt;
    uint32_t snd_max;           /* snd_nxt goes back to send again */
    uint32_t snd_end;           /* the end of what has been written, */
    int fin;                    /* and nothing comes after it but a FIN */
    uint32_t snd_wnd;           /* how much they take after snd_una */
    uint32_t snd_wl1, snd_wl2;  /* seq and ack of who said so */
    uint32_t mss;
    uint32_t cwnd, ssthresh;    /* how much the network takes: RFC 5681 */
    int repeats;                /* of the same ack, a sign of a loss */

    uint32_t rto;               /* how long to wait for an ack */
    int srtt, rttvar;           /* times 8 and 4, 0 if not known yet */
    int stuck;                  /* the card had no room for a packet */
    int timing;                 /* how long until timed_seq is confirmed? */
    uint32_t timed_seq, timed_at;
    int timer;                  /* running: until when? */
    uint32_t timer_at;
    uint32_t progress;          /* when something was last confirmed */
    int leaving;                /* it ends at that time in any case */
    uint32_t leave_at;

    uint8_t *in;                /* bytes from rd to rcv_nxt, and pieces */
    uint32_t rd;                /* the next one the program reads */
    uint32_t rcv_nxt;
    uint32_t told;              /* they know that they may send up to here */
    int fin_seen, fin_done;     /* their FIN; done: nothing is missing */
    uint32_t fin_at;
    int pieces;
    struct { uint32_t from, to; } piece[PIECES];
    int ack_due;                /* after this batch of packets */
    uint32_t answered;          /* the last answer to a strange packet */
} conns[CONNS];

static int before(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}

static uint32_t min(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static int due(uint32_t tick)
{
    return !before(timer_ticks(), tick);
}

static void from_ring(uint8_t *dst, const uint8_t *ring, uint32_t size,
                      uint32_t seq, uint32_t n)
{
    uint32_t at = seq % size, first = min(n, size - at);
    memcpy(dst, ring + at, first);
    memcpy(dst + first, ring, n - first);
}

static void to_ring(uint8_t *ring, uint32_t size, uint32_t seq,
                    const uint8_t *src, uint32_t n)
{
    uint32_t at = seq % size, first = min(n, size - at);
    memcpy(ring + at, src, first);
    memcpy(ring, src + first, n - first);
}

/* ---- the table --------------------------------------------------------- */

static void conn_free(struct conn *c)
{
    kfree(c->in);
    kfree(c->out);
    memset(c, 0, sizeof(*c));
}

/* It is over, because of an error. What has arrived can still be read. */
static void conn_fail(struct conn *c, int error)
{
    if (!c->open) {
        conn_free(c);
        return;
    }
    kfree(c->out);
    c->out = 0;
    c->state = DEAD;
    c->error = error;
    c->timer = c->stuck = c->ack_due = 0;       /* say nothing any more */
    net_wake(c);
}

/* A free one. If there is none, one that nobody needs any more: that isn't
 * nice to the other side, but better than to let them block us. */
static struct conn *conn_new(void)
{
    struct conn *found = 0;
    for (struct conn *c = conns; c < conns + CONNS; c++) {
        if (c->state == FREE)
            return c;
        if (c->leaving && (!found || before(c->leave_at, found->leave_at)))
            found = c;
    }
    if (found)
        conn_free(found);
    return found;
}

static void start_timer(struct conn *c)
{
    c->timer = 1;
    c->timer_at = timer_ticks() + c->rto;
}

/* ---- sending ----------------------------------------------------------- */

/* The window to tell them: up to where there is room. But not of a few bytes
 * more than last time, or they would come in tiny packets. */
static uint32_t window(const struct conn *c)
{
    uint32_t edge = c->rd + IN_SIZE;
    if (edge - c->told < MSS)
        edge = c->told;
    return before(c->rcv_nxt, edge) ? edge - c->rcv_nxt : 0;
}

/* Send n bytes from seq on, with these flags. -1 if that isn't possible
 * right now. */
static int send(struct conn *c, uint32_t seq, uint32_t n, int flags)
{
    uint8_t *p = ip_data();
    uint32_t header = 20, wnd = flags & SYN ? IN_SIZE : window(c);
    memset(p, 0, 20);
    if (flags & SYN) {
        p[20] = 2;              /* option: our MSS */
        p[21] = 4;
        put16(p + 22, MSS);
        header = 24;
    }
    put16(p, c->our_port);
    put16(p + 2, c->port);
    put32(p + 4, seq);
    put32(p + 8, flags & ACK ? c->rcv_nxt : 0);
    p[12] = (uint8_t)(header / 4 << 4);
    p[13] = (uint8_t)flags;
    put16(p + 14, wnd);
    from_ring(p + header, c->out, OUT_SIZE, seq, n);
    put16(p + 16, net_checksum(net.ip, c->ip, PROTO_TCP, p, header + n));
    if (ip_send(c->ip, PROTO_TCP, header + n) < 0)
        return -1;
    if (flags & ACK) {
        c->told = c->rcv_nxt + wnd;
        c->ack_due = 0;
    }
    return 0;
}

static void send_ack(struct conn *c)
{
    if (send(c, c->snd_max, 0, ACK) < 0)
        c->ack_due = 1;         /* later, then */
}

/* Answer a packet that doesn't fit into the connection. Not each one, or
 * two that disagree would answer each other forever. */
static void answer(struct conn *c)
{
    if (c->answered == timer_ticks())
        return;
    c->answered = timer_ticks();
    send_ack(c);
}

/* End a connection without a goodbye. */
static void conn_reset(struct conn *c)
{
    if (c->state >= SYN_RCVD && c->state < TIME_WAIT)
        send(c, c->snd_max, 0, RST | ACK);
    conn_free(c);
}

/* Send all that may be sent now. */
static void output(struct conn *c)
{
    if (c->state < ESTABLISHED || c->state >= TIME_WAIT || !c->out)
        return;
    while (!before(c->snd_end, c->snd_nxt)) {       /* no FIN sent yet */
        uint32_t left = c->snd_end - c->snd_nxt;
        uint32_t flight = c->snd_nxt - c->snd_una;
        uint32_t limit = min(c->snd_wnd, c->cwnd);
        uint32_t room = limit > flight ? limit - flight : 0;
        uint32_t n = min(left, c->mss);
        if (n > room)           /* a small packet only if nothing else goes */
            n = flight ? 0 : room;
        int fin = c->fin && n == left;
        if (!n && !fin)
            break;
        if (send(c, c->snd_nxt, n, ACK | (n == left ? PSH : 0) |
                                   (fin ? FIN : 0)) < 0) {
            c->stuck = 1;       /* go on when there is room again */
            return;
        }
        c->snd_nxt += n + (uint32_t)fin;
        if (before(c->snd_max, c->snd_nxt)) {
            if (!c->timing) {
                c->timing = 1;
                c->timed_seq = c->snd_nxt;
                c->timed_at = timer_ticks();
            }
            c->snd_max = c->snd_nxt;
        }
        if (!c->timer) {
            c->progress = timer_ticks();
            start_timer(c);
        }
    }
    /* They have no room. Ask from time to time if that has changed: the
     * packet that tells us may get lost. */
    if (c->snd_nxt == c->snd_una && c->snd_end != c->snd_nxt && !c->timer) {
        c->progress = timer_ticks();
        start_timer(c);
    }
}

/* No answer in time, or a loss that the acks tell us about: send again from
 * snd_una on, and more carefully. */
static void again(struct conn *c)
{
    c->ssthresh = min(c->snd_max - c->snd_una, c->snd_wnd) / 2;
    if (c->ssthresh < 2 * c->mss)
        c->ssthresh = 2 * c->mss;
    c->cwnd = c->mss;
    c->snd_nxt = c->snd_una;
    c->timing = 0;              /* which of the two would be confirmed? */
    c->repeats = 0;
    output(c);
}

static void timeout(struct conn *c)
{
    uint32_t limit = c->state <= SYN_RCVD ? OPEN_LIMIT : SILENCE_LIMIT;
    c->timer = 0;
    if (due(c->progress + limit)) {
        if (c->state > SYN_RCVD)
            send(c, c->snd_max, 0, RST | ACK);
        conn_fail(c, NET_NO_ANSWER);
        return;
    }
    c->rto = min(2 * c->rto, RTO_MAX);
    start_timer(c);
    if (c->state == SYN_SENT) {
        send(c, c->iss, 0, SYN);
    } else if (c->state == SYN_RCVD) {
        send(c, c->iss, 0, SYN | ACK);
    } else if (c->snd_nxt == c->snd_una && !c->snd_wnd) {
        /* Send one byte that they don't want: they have to answer. */
        if (c->snd_end != c->snd_una && send(c, c->snd_una, 1, ACK) == 0 &&
            c->snd_max == c->snd_una)
            c->snd_max++;
    } else {
        if (c->rto > 4 * RTO_MIN)       /* maybe their card is another now */
            ip_doubt(c->ip);
        again(c);
    }
}

/* ---- receiving --------------------------------------------------------- */

struct segment {
    uint32_t src, from, to;     /* address and ports */
    uint32_t seq, ack, wnd;
    int flags;
    const uint8_t *data;
    uint32_t len;
    uint32_t mss;               /* the option, or 0 */
};

/* The answer to a segment that belongs to nothing here. */
static void refuse(const struct segment *s)
{
    struct conn c;              /* just for send */
    if (s->flags & RST)
        return;
    memset(&c, 0, sizeof(c));
    c.ip = s->src;
    c.port = s->from;
    c.our_port = s->to;
    c.rcv_nxt = c.told = s->seq + s->len + !!(s->flags & SYN) +
                         !!(s->flags & FIN);
    c.rd = c.rcv_nxt - IN_SIZE;         /* no window */
    if (s->flags & ACK)
        send(&c, s->ack, 0, RST);
    else
        send(&c, 0, 0, RST | ACK);
}

static void enter_time_wait(struct conn *c)
{
    kfree(c->in);
    kfree(c->out);
    c->in = c->out = 0;
    c->state = TIME_WAIT;
    c->timer = 0;
    c->leaving = 1;
    c->leave_at = timer_ticks() + TIME_WAIT_FOR;
}

/* Both sides know their first numbers now. A caller can send already, but
 * there is nothing to tell him before a program has accepted him. */
static int established(struct conn *c, const struct segment *s)
{
    if (!c->in && !(c->in = kmalloc(IN_SIZE)))
        return -1;
    c->state = ESTABLISHED;
    c->snd_una = s->ack;
    c->snd_wnd = s->wnd;
    c->snd_wl1 = s->seq;
    c->snd_wl2 = s->ack;
    c->cwnd = 10 * c->mss;
    c->ssthresh = 65535;
    c->timer = 0;
    c->rto = RTO_FIRST;
    net_wake(c->listener ? c->listener : c);
    return 0;
}

static void their_first(struct conn *c, const struct segment *s)
{
    c->rcv_nxt = c->rd = s->seq + 1;
    c->told = c->rd + IN_SIZE;
    c->mss = min(s->mss ? s->mss : MSS_DEFAULT, MSS);
    if (c->mss < MSS_MIN)
        c->mss = MSS_MIN;
}

/* Nobody else may guess the first number. But if the same two ports are used
 * again soon, it has to be higher than all those of the last time, or the
 * other side takes our SYN for an old one and doesn't answer. So it grows
 * with the time, from another random number for every pair (RFC 6528). */
static uint32_t first_number(const struct conn *c)
{
    return random_for(c->ip, c->port << 16 | c->our_port) + timer_us() * 16;
}

static void open_conn(struct conn *c, enum state state)
{
    c->state = state;
    c->iss = c->snd_una = first_number(c);
    c->snd_nxt = c->snd_max = c->snd_end = c->iss + 1;
    c->rto = RTO_FIRST;
    c->progress = timer_ticks();
    send(c, c->iss, 0, state == SYN_SENT ? SYN : SYN | ACK);
    start_timer(c);
}

/* Somebody wants to connect to a port that a program listens on. No buffers
 * for them until we know that they really are where they say. */
static void listen_input(struct conn *l, const struct segment *s)
{
    static uint32_t calls;
    struct conn *oldest = 0;
    int waiting = 0, half_open = 0;
    for (struct conn *c = conns; c < conns + CONNS; c++) {
        if (!c->listener)
            continue;
        if (c->state != SYN_RCVD) {
            waiting += c->listener == l;
            continue;
        }
        half_open++;            /* on any port, as they share the table */
        if (!oldest || before(c->call, oldest->call))
            oldest = c;
    }
    if (waiting >= WAITING)
        return;                 /* they will ask again */
    /* So many are probably a flood from made-up addresses. A real caller
     * has confirmed his long before it would be the oldest, and must be let
     * in, however many of the others there are. */
    if (half_open >= HALF_OPEN)
        conn_free(oldest);
    struct conn *c = conn_new();
    if (!c)
        return;
    c->listener = l;
    c->call = calls++;
    c->ip = s->src;
    c->port = s->from;
    c->our_port = s->to;
    their_first(c, s);
    open_conn(c, SYN_RCVD);
}

static void syn_sent_input(struct conn *c, const struct segment *s)
{
    if ((s->flags & ACK) && s->ack != c->iss + 1) {
        refuse(s);              /* from an earlier connection */
        return;
    }
    if (s->flags & RST) {
        if (s->flags & ACK)
            conn_fail(c, NET_REFUSED);
        return;
    }
    if (!(s->flags & SYN))
        return;
    their_first(c, s);
    if (s->flags & ACK) {
        if (established(c, s) == 0)
            c->ack_due = 1;
    } else {                    /* both have called at the same moment */
        c->state = SYN_RCVD;
        send(c, c->iss, 0, SYN | ACK);
    }
}

static void measure(struct conn *c)
{
    int took = (int)(timer_ticks() - c->timed_at) + 1;
    c->timing = 0;
    if (!c->srtt) {
        c->srtt = took << 3;
        c->rttvar = took << 1;
    } else {
        int more = took - (c->srtt >> 3);
        c->srtt += more;
        c->rttvar += (more < 0 ? -more : more) - (c->rttvar >> 2);
    }
}

static void ack_input(struct conn *c, const struct segment *s)
{
    uint32_t acked = s->ack - c->snd_una;
    if (before(s->ack, c->snd_una))
        return;                 /* it was overtaken */

    if (acked) {
        if (c->timing && !before(s->ack, c->timed_seq))
            measure(c);
        if (c->srtt)
            c->rto = (uint32_t)((c->srtt >> 3) + c->rttvar);
        else
            c->rto = RTO_FIRST;
        c->rto = c->rto < RTO_MIN ? RTO_MIN : min(c->rto, RTO_MAX);
        c->snd_una = s->ack;
        if (before(c->snd_nxt, s->ack))
            c->snd_nxt = s->ack;
        c->repeats = 0;
        c->cwnd += c->cwnd < c->ssthresh ? min(acked, c->mss)
                                         : c->mss * c->mss / c->cwnd + 1;
        c->cwnd = min(c->cwnd, 65535);
        c->progress = timer_ticks();
        c->timer = 0;
        if (c->snd_una != c->snd_nxt)
            start_timer(c);
    } else if (!s->len && s->wnd == c->snd_wnd && !(s->flags & FIN) &&
               c->snd_nxt != c->snd_una && ++c->repeats == 3) {
        /* They get packets, but not the one after snd_una. Send only that. */
        uint32_t nxt = c->snd_nxt;
        again(c);
        c->snd_nxt = nxt;
        c->cwnd = c->ssthresh;
        c->repeats = 3;
    }

    if (before(c->snd_wl1, s->seq) ||
        (c->snd_wl1 == s->seq && !before(s->ack, c->snd_wl2))) {
        if (!c->snd_wnd && s->wnd && c->snd_una == c->snd_nxt)
            c->timer = 0;       /* it was for asking */
        c->snd_wnd = s->wnd;
        c->snd_wl1 = s->seq;
        c->snd_wl2 = s->ack;
        if (!s->wnd)            /* that may last, but they are alive */
            c->progress = timer_ticks();
    }
    net_wake(c);
}

/* The bytes from `from` to `to` are in the ring. See what is complete. */
static void add_piece(struct conn *c, uint32_t from, uint32_t to)
{
    for (int i = 0; i < c->pieces; ) {
        if (before(to, c->piece[i].from) || before(c->piece[i].to, from)) {
            i++;
            continue;
        }
        if (before(c->piece[i].from, from))
            from = c->piece[i].from;
        if (before(to, c->piece[i].to))
            to = c->piece[i].to;
        c->piece[i] = c->piece[--c->pieces];
        i = 0;                  /* the longer one may touch others */
    }
    if (!before(c->rcv_nxt, from)) {
        if (before(c->rcv_nxt, to))
            c->rcv_nxt = to;
    } else if (c->pieces < PIECES) {
        c->piece[c->pieces].from = from;
        c->piece[c->pieces++].to = to;
    }                           /* else it has to come again */
}

static void data_input(struct conn *c, const struct segment *s)
{
    uint32_t seq = s->seq, end = seq + s->len, edge = c->rd + IN_SIZE;
    const uint8_t *data = s->data;

    if ((s->flags & FIN) && !c->fin_seen && !before(end, c->rcv_nxt) &&
        !before(edge, end)) {
        c->fin_seen = 1;
        c->fin_at = end;
    }
    /* Leave out what we have, what there is no room for, and what can't be:
     * there is nothing after a FIN. */
    if (before(edge, end))
        end = edge;
    if (c->fin_seen && before(c->fin_at, end))
        end = c->fin_at;
    if (before(seq, c->rcv_nxt)) {
        data += c->rcv_nxt - seq;
        seq = c->rcv_nxt;
    }
    if (before(seq, end) && c->in) {
        to_ring(c->in, IN_SIZE, seq, data, end - seq);
        add_piece(c, seq, end);
    }

    if (c->fin_seen && !c->fin_done && !before(c->rcv_nxt, c->fin_at)) {
        c->fin_done = 1;
        c->rcv_nxt = c->fin_at + 1;
        c->pieces = 0;
        if (c->state == ESTABLISHED)
            c->state = CLOSE_WAIT;
        else if (c->state == FIN_WAIT_1)
            c->state = CLOSING;
        else if (c->state == FIN_WAIT_2)
            enter_time_wait(c);
    }
    net_wake(c);
}

/* Read the options, of which only one matters. */
static uint32_t mss_option(const uint8_t *p, uint32_t len)
{
    for (uint32_t i = 0; i < len && p[i] != 0; ) {
        if (p[i] == 1) {
            i++;
            continue;
        }
        if (len - i < 2 || p[i + 1] < 2 || p[i + 1] > len - i)
            break;
        if (p[i] == 2 && p[i + 1] == 4)
            return get16(p + i + 2);
        i += p[i + 1];
    }
    return 0;
}

static struct conn *find_conn(const struct segment *s)
{
    struct conn *listener = 0;
    for (struct conn *c = conns; c < conns + CONNS; c++) {
        if (c->our_port != s->to || c->state == FREE || c->state == DEAD)
            continue;
        if (c->state == LISTEN)
            listener = c;
        else if (c->ip == s->src && c->port == s->from)
            return c;
    }
    return listener;
}

/* For a connection where both sides know each other's numbers. */
static void conn_input(struct conn *c, const struct segment *s)
{
    int flags = s->flags;
    uint32_t edge = c->rd + IN_SIZE;
    uint32_t end = s->seq + s->len + !!(flags & SYN) + !!(flags & FIN);

    if (before(end, c->rcv_nxt) || before(edge, s->seq)) {
        if (!(flags & RST))
            answer(c);
        return;
    }
    if (flags & RST) {
        /* Only with the right number: anybody could send one. */
        if (s->seq == c->rcv_nxt && c->state != TIME_WAIT)
            conn_fail(c, c->state == SYN_RCVD ? NET_REFUSED : NET_RESET);
        else if (c->state != TIME_WAIT)
            answer(c);
        return;
    }
    if (flags & SYN) {
        if (c->state == SYN_RCVD && end == c->rcv_nxt)
            send(c, c->iss, 0, SYN | ACK);      /* ours was lost */
        else
            answer(c);
        return;
    }
    if (!(flags & ACK))
        return;

    if (c->state == SYN_RCVD) {
        if (s->ack != c->iss + 1) {
            refuse(s);
            return;
        }
        if (established(c, s) < 0) {
            conn_reset(c);
            return;
        }
    }
    /* Confirms something that was never sent, or ages ago. */
    if (before(c->snd_max, s->ack) || before(s->ack, c->snd_una - 65535)) {
        answer(c);
        return;
    }
    /* New data for a program that has left. */
    if (!c->open && !c->listener && s->len &&
        before(c->rcv_nxt, s->seq + s->len) && c->state != TIME_WAIT) {
        conn_reset(c);
        return;
    }

    ack_input(c, s);
    if (c->fin && before(c->snd_end, c->snd_una)) {     /* our FIN, too */
        if (c->state == LAST_ACK) {
            conn_free(c);
            return;
        }
        if (c->state == FIN_WAIT_1) {
            c->state = FIN_WAIT_2;
            kfree(c->out);      /* they may take their time */
            c->out = 0;
        } else if (c->state == CLOSING) {
            enter_time_wait(c);
        }
    }
    if (s->len || (flags & FIN)) {
        uint32_t had = c->rcv_nxt;
        data_input(c, s);
        c->ack_due = 1;
        if (c->rcv_nxt == had)
            send_ack(c);        /* for each one, so they notice the gap */
    }
    output(c);
}

void tcp_input(uint32_t src, const uint8_t *p, uint32_t len)
{
    struct segment s;
    if (len < 20)
        return;
    uint32_t header = (p[12] >> 4) * 4u;
    if (header < 20 || header > len)
        return;
    s.src = src;
    s.from = get16(p);
    s.to = get16(p + 2);
    s.seq = get32(p + 4);
    s.ack = get32(p + 8);
    s.flags = p[13] & (FIN | SYN | RST | ACK);
    s.wnd = get16(p + 14);
    s.data = p + header;
    s.len = len - header;
    s.mss = mss_option(p + 20, header - 20);
    if (!s.from || !s.to)
        return;

    struct conn *c = find_conn(&s);
    if (c && c->state == TIME_WAIT && (s.flags & SYN) &&
        before(c->rcv_nxt, s.seq)) {
        conn_free(c);           /* they use the same port for a new one */
        c = find_conn(&s);
    }
    if (!c)
        refuse(&s);
    else if (c->state == SYN_SENT)
        syn_sent_input(c, &s);
    else if (c->state != LISTEN)
        conn_input(c, &s);
    else if ((s.flags & (SYN | ACK | RST)) == SYN)
        listen_input(c, &s);
    else if (s.flags & ACK)
        refuse(&s);
}

/* ---- called by net.c --------------------------------------------------- */

void tcp_flush(void)
{
    for (struct conn *c = conns; c < conns + CONNS; c++) {
        if (c->stuck) {
            c->stuck = 0;
            output(c);
        }
        if (c->ack_due)
            send_ack(c);
    }
}

void tcp_timers(void)
{
    for (struct conn *c = conns; c < conns + CONNS; c++) {
        if (c->leaving && due(c->leave_at))
            conn_reset(c);
        if (c->timer && due(c->timer_at))
            timeout(c);
    }
}

void tcp_unreachable(uint32_t ip, uint32_t from, uint32_t to, uint32_t seq,
                     int error)
{
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->state == SYN_SENT && c->ip == ip && c->our_port == from &&
            c->port == to && c->iss == seq)
            conn_fail(c, error);
}

void tcp_no_neighbour(uint32_t hop)
{
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->state == SYN_SENT && ip_next_hop(c->ip) == hop)
            conn_fail(c, NET_NO_ANSWER);
}

void tcp_lost(void)
{
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->state != FREE && c->state != DEAD)
            conn_fail(c, NET_LOST);
}

/* Has nobody answered yet to our own call? */
static int calling(const struct conn *c)
{
    return c->state == SYN_SENT || c->state == SYN_RCVD;
}

static int port_used(uint32_t port)
{
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->state != FREE && c->our_port == port)
            return 1;
    return 0;
}

/* ---- called by programs ------------------------------------------------ */

/* The end of what can be read so far. */
static uint32_t rcv_end(const struct conn *c)
{
    return c->fin_done ? c->fin_at : c->rcv_nxt;
}

static int tcp_read(void *sock, uint8_t *dst, uint32_t n)
{
    struct conn *c = sock;
    if (!n)
        return 0;
    while (c->rd == rcv_end(c)) {
        if (c->fin_done)        /* all is there, whatever came after it */
            return 0;
        if (c->state == DEAD)
            return c->error;
        if (task_sleep(c) < 0)
            return NET_FAILED;
    }
    n = min(n, rcv_end(c) - c->rd);
    from_ring(dst, c->in, IN_SIZE, c->rd, n);
    c->rd += n;
    /* They may be waiting for room. */
    if (c->state == ESTABLISHED && c->rd + IN_SIZE - c->told >= IN_SIZE / 4)
        send_ack(c);
    return (int)n;
}

static int tcp_write(void *sock, const uint8_t *src, uint32_t n)
{
    struct conn *c = sock;
    for (uint32_t done = 0; done < n; ) {
        if (c->state == DEAD)
            return c->error;
        uint32_t room = OUT_SIZE - (c->snd_end - c->snd_una);
        if (!room || calling(c)) {
            if (task_sleep(c) < 0)
                return NET_FAILED;
            continue;
        }
        room = min(room, n - done);
        to_ring(c->out, OUT_SIZE, c->snd_end, src + done, room);
        c->snd_end += room;
        done += room;
        output(c);
    }
    return (int)n;
}

static uint32_t tcp_ready(void *sock)
{
    struct conn *c = sock;
    uint32_t bits = 0;
    if (c->state == DEAD)
        return POLL_READ | POLL_WRITE;
    if (c->rd != rcv_end(c) || c->fin_done)
        bits |= POLL_READ;
    if (OUT_SIZE - (c->snd_end - c->snd_una) >= 4096 && !calling(c))
        bits |= POLL_WRITE;
    return bits;
}

static void tcp_close(void *sock, int abort)
{
    struct conn *c = sock;
    c->open = 0;
    if (c->state == DEAD) {
        conn_free(c);
        return;
    }
    /* If something wasn't read, they shouldn't think that it was. */
    if (abort || c->rd != rcv_end(c) || calling(c)) {
        conn_reset(c);
        return;
    }
    kfree(c->in);
    c->in = 0;
    c->pieces = 0;
    c->fin = 1;
    c->state = c->state == ESTABLISHED ? FIN_WAIT_1 : LAST_ACK;
    c->leaving = 1;
    c->leave_at = timer_ticks() + CLOSE_LIMIT;
    output(c);
}

static const struct socket_ops tcp_ops = {
    .read = tcp_read, .write = tcp_write, .ready = tcp_ready,
    .close = tcp_close,
};

int tcp_connect(uint32_t ip, uint32_t port, int wait, struct file **f)
{
    int rc = wait ? net_up(~0u, 0) : net.ip ? 0 : NET_NOT_YET;
    if (rc < 0)
        return rc;
    if (!ip_has_route(ip) || !port || port > 0xFFFF)
        return NET_NO_ROUTE;
    struct conn *c = conn_new();
    if (!c)
        return NET_NO_ROOM;
    c->in = kmalloc(IN_SIZE);
    c->out = kmalloc(OUT_SIZE);
    if (!c->in || !c->out || !(*f = file_socket(&tcp_ops, c))) {
        conn_free(c);
        return NET_NO_ROOM;
    }
    do
        c->our_port = 49152 + random_u32() % 16384;
    while (port_used(c->our_port));
    c->ip = ip;
    c->port = port;
    c->open = 1;
    open_conn(c, SYN_SENT);

    while (wait && rc == 0 && calling(c))
        rc = task_sleep(c);
    if (rc == 0 && c->state != DEAD)
        return 0;
    if (rc == 0)
        rc = c->error;
    file_discard(*f, "");
    file_close(*f);
    return rc;
}

/* Has this connection come in at l and waits to be accepted? */
static int is_waiting(const struct conn *c, const struct conn *l)
{
    return c->listener == l && c->state >= ESTABLISHED;
}

/* The first one that did, or 0. */
static struct conn *next_waiting(const struct conn *l)
{
    struct conn *first = 0;
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (is_waiting(c, l) && (!first || before(c->call, first->call)))
            first = c;
    return first;
}

static int listen_read(void *sock, uint8_t *dst, uint32_t n)
{
    (void)sock;
    (void)dst;
    (void)n;
    return NET_FAILED;
}

static int listen_write(void *sock, const uint8_t *src, uint32_t n)
{
    (void)sock;
    (void)src;
    (void)n;
    return NET_FAILED;
}

static uint32_t listen_ready(void *sock)
{
    struct conn *l = sock;
    return l->state == DEAD || next_waiting(l) ? POLL_READ : 0;
}

static void listen_close(void *sock, int abort)
{
    struct conn *l = sock;
    (void)abort;
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->listener == l)
            conn_reset(c);
    conn_free(l);
}

static const struct socket_ops listen_ops = {
    .read = listen_read, .write = listen_write, .ready = listen_ready,
    .close = listen_close,
};

int tcp_listen(uint32_t port, struct file **f)
{
    int rc = net_up(~0u, 0);
    if (rc < 0)
        return rc;
    if (!port || port > 0xFFFF)
        return NET_FAILED;
    for (struct conn *c = conns; c < conns + CONNS; c++)
        if (c->state == LISTEN && c->our_port == port)
            return NET_PORT_USED;
    struct conn *l = conn_new();
    if (!l || !(*f = file_socket(&listen_ops, l)))
        return NET_NO_ROOM;
    l->state = LISTEN;
    l->our_port = port;
    l->open = 1;
    return 0;
}

int tcp_accept(struct file *listener, struct file **f, uint32_t *from)
{
    struct conn *l = file_get_socket(listener, &listen_ops), *c;
    if (!l)
        return NET_FAILED;
    if (l->state == DEAD)
        return l->error;
    c = next_waiting(l);
    if (!c)
        return NET_NOT_YET;
    while ((!c->out && !(c->out = kmalloc(OUT_SIZE))) ||
           !(*f = file_socket(&tcp_ops, c))) {
        /* He can wait until there is memory. But if those behind him have
         * it, that may be never: then the last of them has to go. */
        struct conn *last = c;
        for (struct conn *o = conns; o < conns + CONNS; o++)
            if (is_waiting(o, l) && before(last->call, o->call))
                last = o;
        if (last == c)
            return NET_NO_ROOM;
        conn_reset(last);
    }
    c->listener = 0;
    c->open = 1;
    *from = c->ip;
    return 0;
}
