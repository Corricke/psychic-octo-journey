#include "lib.h"
#include "inet.h"

const char *net_error(int code)
{
    static const char *const text[] = {
        [-NET_FAILED] = "failed",
        [-NET_NO_CARD] = "there is no network card that OctoOS knows",
        [-NET_NO_CABLE] = "the network cable is not connected",
        [-NET_NO_DHCP] = "the network gives us no address (no answer to DHCP)",
        [-NET_NOT_YET] = "the network is not ready",
        [-NET_NO_ROUTE] = "that address can't be reached",
        [-NET_NO_ANSWER] = "no answer",
        [-NET_REFUSED] = "connection refused",
        [-NET_RESET] = "connection broken off by the other side",
        [-NET_NO_ROOM] = "out of memory, or too many connections",
        [-NET_PORT_USED] = "that port is in use",
        [-NET_LOST] = "the network has taken our address back",
        [-NET_NO_DNS] = "no name server answers",
        [-NET_NO_NAME] = "there is no such host",
    };
    /* If the cable is off, that explains it. The kernel only looks at that
     * as long as it has no address. */
    struct net_info info;
    if ((code == NET_NO_ANSWER || code == NET_NO_DNS) &&
        net_info(&info) == 0 && !info.link)
        code = NET_NO_CABLE;
    unsigned i = 0u - (unsigned)code;
    return i < sizeof(text) / sizeof(text[0]) && text[i] ? text[i] : "failed";
}

int net_start(void)
{
    int rc = _sys(20, 150, 0, 0);
    if (rc != NET_NOT_YET)
        return rc;
    fdprintf(2, "waiting for the network...\n");
    return _sys(20, -1, 0, 0);
}

char *net_text(unsigned ip, char text[16])
{
    char *p = text;
    for (int shift = 24; shift >= 0; shift -= 8) {
        unsigned n = ip >> shift & 255;
        if (n >= 100)
            *p++ = (char)('0' + n / 100);
        if (n >= 10)
            *p++ = (char)('0' + n / 10 % 10);
        *p++ = (char)('0' + n % 10);
        *p++ = shift ? '.' : '\0';
    }
    return text;
}

/* Four numbers and nothing else. */
static int parse_ip(const char *s, unsigned *ip)
{
    *ip = 0;
    for (int i = 0; i < 4; i++) {
        unsigned n = 0, digits = 0;
        for (; *s >= '0' && *s <= '9' && digits < 4; s++, digits++)
            n = n * 10 + (unsigned)(*s - '0');
        if (!digits || digits > 3 || n > 255 || *s != (i < 3 ? '.' : '\0'))
            return -1;
        s++;
        *ip = *ip << 8 | n;
    }
    return 0;
}

/* ---- DNS --------------------------------------------------------------- */

/* The kernel only carries the packets. What a name server sends can't be
 * trusted, and here a mistake would cost no more than this program. */

#define NAME_MAX   254
#define TYPE_A     1
#define TYPE_CNAME 5

static unsigned get16(const unsigned char *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

/* Write a name as DNS does, each part with its length before it. Returns
 * how long that is, 0 if it is no name. */
static int put_name(unsigned char *p, const char *name)
{
    int n = 0, len = (int)strlen(name);
    if (len && name[len - 1] == '.')
        len--;
    if (!len || len >= NAME_MAX)
        return 0;
    for (int i = 0; i <= len; i++) {
        int part = 0;
        while (i + part < len && name[i + part] != '.')
            part++;
        if (!part || part > 63)
            return 0;
        p[n++] = (unsigned char)part;
        for (; part; part--)
            p[n++] = (unsigned char)name[i++];
    }
    p[n++] = 0;
    return n;
}

/* Read the name at pos, in lower case with dots. It may go on elsewhere in
 * the packet, but only before the place that says so, so this ends. Returns
 * the position after it, or -1. */
static int get_name(const unsigned char *p, int len, int pos, char *name)
{
    int n = 0, after = -1, limit = pos;
    for (;;) {
        if (pos >= len)
            return -1;
        int part = p[pos++];
        if (part >= 0xC0) {
            if (pos >= len)
                return -1;
            int to = (part & 0x3F) << 8 | p[pos++];
            if (after < 0)
                after = pos;
            if (to >= limit)
                return -1;
            limit = pos = to;
            continue;
        }
        if (part > 63 || pos + part > len || n + part + 1 >= NAME_MAX)
            return -1;
        if (!part)
            break;
        while (part--)
            name[n++] = lower((char)p[pos++]);
        name[n++] = '.';
    }
    name[n] = '\0';
    return after < 0 ? pos : after;
}

/* Look for the address in an answer to our question, which has q_len bytes
 * and is about `name`. Returns 0, an error, or 1 if it isn't an answer to
 * it. */
static int read_answer(const unsigned char *p, int len,
                       const unsigned char *question, int q_len,
                       unsigned *ip)
{
    static char want[NAME_MAX], name[NAME_MAX];
    if (len < q_len || !(p[2] & 0x80) || (p[2] & 0x78) ||
        get16(p) != get16(question) || get16(p + 4) != 1)
        return 1;
    for (int i = 12; i < q_len; i++)
        if (lower((char)p[i]) != lower((char)question[i]))
            return 1;
    int code = p[3] & 15;
    if (code)
        return code == 3 ? NET_NO_NAME : NET_NO_DNS;

    /* A name can stand for another one, whose address is then usually in the
     * same answer, but not always after it. */
    if (get_name(p, len, 12, want) < 0)
        return 1;
    int count = (int)get16(p + 6);
    for (int round = 0; round < 8; round++) {
        int pos = q_len, renamed = 0;
        for (int i = 0; i < count; i++) {
            pos = get_name(p, len, pos, name);
            if (pos < 0 || pos + 10 > len)
                break;
            unsigned type = get16(p + pos), class = get16(p + pos + 2);
            int size = (int)get16(p + pos + 8);
            pos += 10;
            if (pos + size > len)
                break;
            if (class == 1 && strcmp(name, want) == 0) {
                if (type == TYPE_A && size == 4) {
                    *ip = get16(p + pos) << 16 | get16(p + pos + 2);
                    return 0;
                }
                if (type == TYPE_CNAME && get_name(p, len, pos, name) > 0) {
                    memcpy(want, name, sizeof(want));
                    renamed = 1;
                }
            }
            pos += size;
        }
        if (!renamed)
            break;
    }
    return NET_NO_NAME;         /* it exists, but without an address */
}

void net_lookup_begin(struct net_lookup *l, const char *host)
{
    unsigned char *q = l->question;
    memset(l, 0, sizeof(*l));
    l->fd = -1;
    l->began = ticks();
    if (parse_ip(host, &l->ip) == 0)
        return;
    int n = put_name(q + 12, host);
    if (!n) {
        l->error = NET_NO_NAME;
        return;
    }
    q[2] = 1;                   /* please ask others if you don't know */
    q[5] = 1;                   /* one question */
    q[12 + n + 1] = TYPE_A;
    q[12 + n + 3] = 1;          /* the internet */
    l->len = 12 + n + 4;
    l->error = NET_NO_DNS;      /* until somebody knows better */
}

/* The question to the next server: both are asked twice. NET_NOT_YET if one has
 * it, or why nobody is left. */
static int ask_next(struct net_lookup *l)
{
    struct net_info info;
    int rc = net_ready(l->began);
    if (rc < 0)
        return rc;
    while (l->turn < 4) {
        net_info(&info);
        unsigned server = info.dns[l->turn % 2], id = net_random();
        if (!server) {
            l->turn++;
            continue;
        }
        rc = net_begin_udp(server, 53);
        if (rc == NET_NOT_YET)
            return rc;          /* the network has gone just now */
        l->turn++;
        l->error = rc < 0 ? rc : NET_NO_DNS;
        if (rc < 0)
            continue;
        l->fd = rc;
        l->asked = ticks();
        l->question[0] = (unsigned char)(id >> 8);
        l->question[1] = (unsigned char)id;
        if (write(l->fd, l->question, l->len) == l->len)
            return NET_NOT_YET;
        net_lookup_end(l);
    }
    return l->error;
}

/* Has this server answered? One packet at a time: there can be many that are
 * no answer, from somebody who wants to be taken for the server. */
static int look(struct net_lookup *l)
{
    static unsigned char answer[1500];
    int over = ticks() - l->asked >= (l->turn > 2 ? 200 : 100), rc = 1;
    if (net_wait(CAN_READ(l->fd), over)) {
        int n = read(l->fd, answer, sizeof(answer));
        rc = n < 0 ? NET_NO_DNS
                   : read_answer(answer, n, l->question, l->len, &l->ip);
    }
    return rc <= 0 ? rc : over ? NET_NO_DNS : NET_NOT_YET;
}

int net_lookup_step(struct net_lookup *l, unsigned *ip)
{
    if (l->len) {
        int rc = l->fd < 0 ? NET_NO_DNS : look(l);
        if (rc == NET_NO_DNS) {
            net_lookup_end(l);
            rc = ask_next(l);
        }
        if (rc == NET_NOT_YET)
            return rc;
        net_lookup_end(l);
        l->error = rc;
        l->len = 0;
    }
    *ip = l->ip;
    return l->error;
}

unsigned net_lookup_wants(const struct net_lookup *l)
{
    return l->fd < 0 ? 0 : CAN_READ(l->fd);
}

void net_lookup_end(struct net_lookup *l)
{
    if (l->fd >= 0)
        close(l->fd);
    l->fd = -1;
}

int net_lookup(const char *host, unsigned *ip)
{
    struct net_lookup l;
    int rc;
    net_lookup_begin(&l, host);
    while ((rc = net_lookup_step(&l, ip)) == NET_NOT_YET)
        net_wait(net_lookup_wants(&l), SECOND / 10);
    return rc;
}
