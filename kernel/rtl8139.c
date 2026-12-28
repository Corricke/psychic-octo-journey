#include "nic.h"
#include "heap.h"
#include "io.h"
#include "string.h"
#include "timer.h"

/*
 * Realtek RTL8139: the 100 Mbit card of countless PCs around the year 2000.
 * It writes what it receives into one big ring, each frame with a header of
 * four bytes, and has four places for frames to send.
 */

/* Registers, as I/O ports from `base` on. */
#define MAC       0x00
#define MULTICAST 0x08
#define TX_STATUS 0x10          /* four of each */
#define TX_ADDR   0x20
#define RX_ADDR   0x30
#define COMMAND   0x37
#define RX_READ   0x38          /* how far we have read, minus 16, */
#define RX_WRITTEN 0x3A         /* and how far the card has written */
#define IRQ_MASK  0x3C
#define IRQ_WHY   0x3E          /* writing ones clears them */
#define TX_CONFIG 0x40
#define RX_CONFIG 0x44
#define CONFIG_1  0x52
#define MEDIA     0x58

#define CMD_EMPTY 0x01          /* nothing received */
#define CMD_TX    0x04
#define CMD_RX    0x08
#define CMD_RESET 0x10

#define IRQ_ALL   0x007F        /* received, sent, errors, no room, link */
#define MEDIA_NO_LINK 0x04

#define TX_ABORTED 0x40000000
#define TX_OVER    0x4000C000   /* sent, or given up */
#define TX_EARLY   0x00080000   /* begin when 256 bytes are in the card */
#define TX_NORMAL  0x03000700   /* the usual gap, long bursts */
#define TX_CLEAR_ABORT 0x01

/* Frames for us and broadcasts, whole ones only, in a ring of 64 KiB. With
 * a smaller one the card could be told not to split frames at its end, but
 * then one that is too long would go over the memory behind it. */
#define RX_NORMAL  (7 << 13 | 3 << 11 | 7 << 8 | 0x0A)

#define RX_OK      0x0001
#define RX_BAD     0x003E
#define RX_RING    65536u
#define TX_COUNT   4
#define TX_SIZE    1536

static uint16_t base;
static uint8_t *rx, *tx;
static uint32_t rx_at;          /* where the next frame starts */
static uint32_t tx_next;
static int tx_used[TX_COUNT];

static int rtl_link(void)
{
    return !(inb(base + MEDIA) & MEDIA_NO_LINK);
}

static int rtl_send(const uint8_t *frame, uint32_t len)
{
    uint16_t status = (uint16_t)(base + TX_STATUS + 4 * tx_next);
    if (len > FRAME_MAX)
        return -1;
    if (tx_used[tx_next]) {
        uint32_t s = inl(status);
        if (!(s & TX_OVER))
            return -1;
        if (s & TX_ABORTED)
            outl(base + TX_CONFIG, TX_NORMAL | TX_CLEAR_ABORT);
    }
    uint8_t *buf = tx + tx_next * TX_SIZE;
    memcpy(buf, frame, len);
    __asm__ volatile ("" : : : "memory");       /* first that, then this */
    outl((uint16_t)(base + TX_ADDR + 4 * tx_next), (uint32_t)buf);
    outl(status, TX_EARLY | len);
    tx_used[tx_next] = 1;
    tx_next = (tx_next + 1) % TX_COUNT;
    return 0;
}

static int rtl_receive(uint8_t *frame)
{
    if (inb(base + COMMAND) & CMD_EMPTY)
        return 0;
    __asm__ volatile ("" : : : "memory");
    uint32_t status = rx[rx_at] | (uint32_t)rx[rx_at + 1] << 8;
    uint32_t len = rx[rx_at + 2] | (uint32_t)rx[rx_at + 3] << 8;
    if (len == 0xFFF0)          /* it is still writing it */
        return 0;
    if (!(status & RX_OK) || (status & RX_BAD) || len < 4 ||
        len > RX_RING - 8) {
        rx_at = inw(base + RX_WRITTEN) & 0xFFFC;    /* skip them all */
        outw(base + RX_READ, (uint16_t)(rx_at - 16));
        return -1;
    }
    int n = (int)len - 4;       /* without the checksum */
    if (n > 0 && n <= FRAME_MAX) {
        uint32_t from = (rx_at + 4) % RX_RING, part = RX_RING - from;
        if (part > (uint32_t)n)
            part = (uint32_t)n;
        memcpy(frame, rx + from, part);
        memcpy(frame + part, rx, (uint32_t)n - part);
    } else {
        n = -1;
    }
    rx_at = (rx_at + 4 + len + 3) / 4 * 4 % RX_RING;
    outw(base + RX_READ, (uint16_t)(rx_at - 16));
    return n;
}

static int rtl_irq_check(void)
{
    uint16_t why = inw(base + IRQ_WHY);
    if (!(why & IRQ_ALL))
        return 0;
    outw(base + IRQ_MASK, 0);
    outw(base + IRQ_WHY, why);
    return 1;
}

static void rtl_irq_on(void)
{
    outw(base + IRQ_MASK, IRQ_ALL);
}

static struct nic nic = {
    .name = "Realtek RTL8139",
    .link = rtl_link,
    .send = rtl_send,
    .receive = rtl_receive,
    .irq_check = rtl_irq_check,
    .irq_on = rtl_irq_on,
};

const struct nic *rtl8139_start(const struct pci_dev *d)
{
    /* The same chip, under the names of D-Link and Accton too. */
    uint32_t id = (uint32_t)d->vendor << 16 | d->device;
    uint32_t bar = pci_read(d, PCI_BAR0);
    if ((id != 0x10EC8139 && id != 0x11861300 && id != 0x11131211) ||
        !(bar & 1) || !(bar & 0xFFFC))
        return 0;
    /* What there is already is from an earlier attempt. */
    if (!rx)
        rx = kmalloc_aligned(RX_RING + 16, 16); /* it asks for those 16 */
    if (!tx)
        tx = kmalloc_aligned(TX_COUNT * TX_SIZE, 16);
    if (!rx || !tx)
        return 0;
    pci_enable(d, PCI_CMD_IO | PCI_CMD_MASTER);
    base = (uint16_t)(bar & 0xFFFC);

    outb(base + CONFIG_1, 0);   /* wake up */
    outb(base + COMMAND, CMD_RESET);
    uint32_t start = timer_ticks();
    while (inb(base + COMMAND) & CMD_RESET)
        if (timer_ticks() - start > TIMER_HZ / 10)
            return 0;
    for (int i = 0; i < 6; i++)
        nic.mac[i] = inb((uint16_t)(base + MAC + i));
    outw(base + IRQ_MASK, 0);
    outl(base + MULTICAST, 0);
    outl(base + MULTICAST + 4, 0);
    outl(base + RX_ADDR, (uint32_t)rx);
    outb(base + COMMAND, CMD_TX | CMD_RX);
    outl(base + RX_CONFIG, RX_NORMAL);  /* only once they are on */
    outl(base + TX_CONFIG, TX_NORMAL);
    nic.irq = pci_irq(d);
    return &nic;
}
