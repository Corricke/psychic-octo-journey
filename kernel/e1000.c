#include "nic.h"
#include "heap.h"
#include "io.h"
#include "paging.h"
#include "string.h"
#include "timer.h"

/*
 * Intel 8254x gigabit cards: the one QEMU has unless told otherwise, those
 * of VirtualBox and VMware, and many PCs of the 2000s. The later ones
 * (8257x and so on) look similar but have to be started differently.
 */

/* Registers, as indexes of 32-bit words. */
#define CTRL   (0x0000 / 4)
#define STATUS (0x0008 / 4)
#define ICR    (0x00C0 / 4)     /* why it interrupts; reading clears it */
#define IMS    (0x00D0 / 4)     /* for which reasons it may */
#define IMC    (0x00D8 / 4)     /* and for which no longer */
#define RCTL   (0x0100 / 4)
#define TCTL   (0x0400 / 4)
#define TIPG   (0x0410 / 4)
#define RDBAL  (0x2800 / 4)     /* received frames: address of the ring, */
#define RDBAH  (0x2804 / 4)
#define RDLEN  (0x2808 / 4)     /* its size, */
#define RDH    (0x2810 / 4)     /* the card is here, */
#define RDT    (0x2818 / 4)     /* and must not get past here */
#define RDTR   (0x2820 / 4)
#define TDBAL  (0x3800 / 4)     /* the same for frames to send */
#define TDBAH  (0x3804 / 4)
#define TDLEN  (0x3808 / 4)
#define TDH    (0x3810 / 4)
#define TDT    (0x3818 / 4)
#define RXCSUM (0x5000 / 4)
#define MTA    (0x5200 / 4)     /* multicast table, 128 words */
#define RAL    (0x5400 / 4)     /* its MAC address */
#define RAH    (0x5404 / 4)
#define REGS_SIZE 0x20000

#define CTRL_LRST     0x00000008
#define CTRL_ASDE     0x00000020
#define CTRL_SLU      0x00000040        /* set link up */
#define CTRL_ILOS     0x00000080
#define CTRL_FRCSPD   0x00000800
#define CTRL_FRCDPLX  0x00001000
#define CTRL_RST      0x04000000
#define CTRL_PHY_RST  0x80000000

#define STATUS_LINK   0x02
#define RAH_VALID     0x80000000

#define RCTL_ON       0x00000002
#define RCTL_BROADCAST 0x00008000       /* and buffers of 2048 bytes */

#define TCTL_ON       0x00000002
#define TCTL_PAD      0x00000008
#define TCTL_RETRIES  (0x0F << 4)
#define TCTL_DISTANCE (0x40 << 12)
#define TIPG_NORMAL   (10 | 8 << 10 | 6 << 20)

#define IRQ_LINK      0x04
#define IRQ_RX_LOW    0x10
#define IRQ_RX_LOST   0x40
#define IRQ_RX        0x80

struct rx_desc {
    uint32_t addr, addr_high;
    uint16_t length, checksum;
    uint8_t status, errors;
    uint16_t special;
};
#define RX_DONE 0x01
#define RX_END  0x02            /* the frame ends in this buffer */
#define RX_BAD  0x97            /* errors, other than of checksums inside */

struct tx_desc {
    uint32_t addr, addr_high;
    uint16_t length;
    uint8_t checksum, cmd, status, checksum_start;
    uint16_t special;
};
#define TX_DONE 0x01
#define TX_CMD  0x0B            /* a whole frame, add the checksum, report */

#define RX_COUNT 128            /* the card wants a multiple of 8 */
#define TX_COUNT 32
#define RX_SIZE  2048
#define TX_SIZE  1536

static volatile uint32_t *regs;
static volatile struct rx_desc *rx;
static volatile struct tx_desc *tx;
static uint8_t *rx_buf, *tx_buf;
static uint32_t rx_next, tx_next;
static int rx_skip;             /* in the middle of a frame that is too long */

/* The compiler must not move accesses to the buffers across those to the
 * descriptors and registers. The CPU doesn't. */
#define barrier() __asm__ volatile ("" : : : "memory")

static int e1000_link(void)
{
    return (regs[STATUS] & STATUS_LINK) != 0;
}

static int e1000_send(const uint8_t *frame, uint32_t len)
{
    /* The next one has to be free too: a full ring looks like an empty one
     * to the card. */
    if (len > FRAME_MAX || !(tx[(tx_next + 1) % TX_COUNT].status & TX_DONE))
        return -1;
    volatile struct tx_desc *d = &tx[tx_next];
    memcpy(tx_buf + tx_next * TX_SIZE, frame, len);
    d->length = (uint16_t)len;
    d->cmd = TX_CMD;
    d->status = 0;
    barrier();
    tx_next = (tx_next + 1) % TX_COUNT;
    regs[TDT] = tx_next;
    return 0;
}

static int e1000_receive(uint8_t *frame)
{
    volatile struct rx_desc *d = &rx[rx_next];
    if (!(d->status & RX_DONE))
        return 0;
    barrier();

    int len = d->length - 4;    /* without the checksum */
    int whole = (d->status & RX_END) && !rx_skip;
    rx_skip = !(d->status & RX_END);
    if (!whole || d->errors & RX_BAD || len <= 0 || len > FRAME_MAX)
        len = -1;
    else
        memcpy(frame, rx_buf + rx_next * RX_SIZE, (uint32_t)len);
    d->status = 0;
    barrier();
    regs[RDT] = rx_next;        /* it can have this one again */
    rx_next = (rx_next + 1) % RX_COUNT;
    return len;
}

static int e1000_irq_check(void)
{
    if (!regs[ICR])
        return 0;
    regs[IMC] = 0xFFFFFFFF;
    return 1;
}

static void e1000_irq_on(void)
{
    regs[IMS] = IRQ_LINK | IRQ_RX_LOW | IRQ_RX_LOST | IRQ_RX;
}

static struct nic nic = {
    .link = e1000_link,
    .send = e1000_send,
    .receive = e1000_receive,
    .irq_check = e1000_irq_check,
    .irq_on = e1000_irq_on,
};

/* Those with a socket for a cable, not for fibre. */
static const struct model {
    uint16_t device;
    const char *name;
} models[] = {
    { 0x100E, "Intel 82540EM" }, { 0x1015, "Intel 82540EM" },
    { 0x1016, "Intel 82540EP" }, { 0x1017, "Intel 82540EP" },
    { 0x101E, "Intel 82540EP" }, { 0x1013, "Intel 82541EI" },
    { 0x1018, "Intel 82541EI" }, { 0x1014, "Intel 82541ER" },
    { 0x1078, "Intel 82541ER" }, { 0x1076, "Intel 82541GI" },
    { 0x1077, "Intel 82541GI" }, { 0x107C, "Intel 82541PI" },
    { 0x1004, "Intel 82543GC" }, { 0x1008, "Intel 82544EI" },
    { 0x100C, "Intel 82544GC" }, { 0x100D, "Intel 82544GC" },
    { 0x100F, "Intel 82545EM" }, { 0x1026, "Intel 82545GM" },
    { 0x1010, "Intel 82546EB" }, { 0x1079, "Intel 82546GB" },
    { 0x1019, "Intel 82547EI" }, { 0x1075, "Intel 82547GI" },
};

static void wait_ticks(uint32_t n)
{
    uint32_t start = timer_ticks();
    while (timer_ticks() - start < n)
        __asm__ volatile ("hlt");
}

/* The address is in a register once the card has read its EEPROM. */
static int read_mac(uint8_t *mac)
{
    uint32_t low = regs[RAL], high = regs[RAH];
    if (!(high & RAH_VALID) || (low & 1) || (!low && !(high & 0xFFFF)))
        return -1;
    for (int i = 0; i < 4; i++)
        mac[i] = (uint8_t)(low >> (8 * i));
    mac[4] = (uint8_t)high;
    mac[5] = (uint8_t)(high >> 8);
    return 0;
}

static int set_up(void)
{
    regs[IMC] = 0xFFFFFFFF;
    regs[RCTL] = 0;
    regs[TCTL] = 0;
    wait_ticks(2);              /* for what it is doing right now */
    int had_mac = read_mac(nic.mac) == 0;
    regs[CTRL] |= CTRL_RST;
    wait_ticks(3);
    regs[IMC] = 0xFFFFFFFF;
    (void)regs[ICR];
    if (read_mac(nic.mac) < 0 && !had_mac)
        return -1;

    const uint8_t *mac = nic.mac;
    regs[RAL] = (uint32_t)mac[3] << 24 | (uint32_t)mac[2] << 16 |
                (uint32_t)mac[1] << 8 | mac[0];
    regs[RAH] = RAH_VALID | (uint32_t)mac[5] << 8 | mac[4];
    for (int i = 0; i < 128; i++)
        regs[MTA + i] = 0;
    regs[CTRL] = (regs[CTRL] & ~(CTRL_LRST | CTRL_ILOS | CTRL_FRCSPD |
                                 CTRL_FRCDPLX | CTRL_PHY_RST)) |
                 CTRL_SLU | CTRL_ASDE;

    for (uint32_t i = 0; i < RX_COUNT; i++) {
        memset((void *)&rx[i], 0, sizeof(rx[i]));
        rx[i].addr = (uint32_t)rx_buf + i * RX_SIZE;
    }
    for (uint32_t i = 0; i < TX_COUNT; i++) {
        memset((void *)&tx[i], 0, sizeof(tx[i]));
        tx[i].addr = (uint32_t)tx_buf + i * TX_SIZE;
        tx[i].status = TX_DONE;
    }
    barrier();

    regs[RDBAL] = (uint32_t)rx;
    regs[RDBAH] = 0;
    regs[RDLEN] = RX_COUNT * sizeof(*rx);
    regs[RDH] = 0;
    regs[RDTR] = 0;             /* report every frame at once */
    regs[RXCSUM] = 0;           /* we check them ourselves */
    regs[RCTL] = RCTL_ON | RCTL_BROADCAST;
    regs[RDT] = RX_COUNT - 1;

    regs[TDBAL] = (uint32_t)tx;
    regs[TDBAH] = 0;
    regs[TDLEN] = TX_COUNT * sizeof(*tx);
    regs[TDH] = 0;
    regs[TDT] = 0;
    regs[TIPG] = TIPG_NORMAL;
    regs[TCTL] = TCTL_ON | TCTL_PAD | TCTL_RETRIES | TCTL_DISTANCE;
    return 0;
}

const struct nic *e1000_start(const struct pci_dev *d)
{
    if (d->vendor != 0x8086)
        return 0;
    nic.name = 0;
    for (uint32_t i = 0; i < sizeof(models) / sizeof(models[0]); i++)
        if (models[i].device == d->device)
            nic.name = models[i].name;
    if (!nic.name)
        return 0;

    /* Its registers are in memory, and below 4 GiB. */
    uint32_t bar = pci_read(d, PCI_BAR0);
    if ((bar & 1) || !(bar & ~0xFu) ||
        ((bar & 6) == 4 && pci_read(d, PCI_BAR0 + 4)))
        return 0;
    static uint8_t *mem;        /* kept for the next card or attempt */
    if (!mem)
        mem = kmalloc_aligned(RX_COUNT * (sizeof(*rx) + RX_SIZE) +
                              TX_COUNT * (sizeof(*tx) + TX_SIZE), 16);
    if (!mem)
        return 0;
    pci_enable(d, PCI_CMD_MEMORY | PCI_CMD_MASTER);
    regs = paging_map_device(bar & ~0xFu, REGS_SIZE);
    if (!regs)
        return 0;
    rx = (volatile struct rx_desc *)mem;
    tx = (volatile struct tx_desc *)(rx + RX_COUNT);
    rx_buf = (uint8_t *)(tx + TX_COUNT);
    tx_buf = rx_buf + RX_COUNT * RX_SIZE;
    nic.irq = pci_irq(d);
    return set_up() == 0 ? &nic : 0;
}
