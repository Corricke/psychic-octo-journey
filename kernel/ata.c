#include "ata.h"
#include "io.h"
#include "timer.h"

#define ATA_DATA    0x1F0
#define ATA_COUNT   0x1F2
#define ATA_LBA0    0x1F3
#define ATA_LBA1    0x1F4
#define ATA_LBA2    0x1F5
#define ATA_DRIVE   0x1F6
#define ATA_STATUS  0x1F7
#define ATA_CMD     0x1F7
#define ATA_CTRL    0x3F6

#define CTRL_NIEN 0x02          /* no interrupts */
#define CTRL_SRST 0x04          /* reset */

#define TIMEOUT (10 * TIMER_HZ)

#define ST_ERR  0x01
#define ST_DRQ  0x08
#define ST_DF   0x20
#define ST_BSY  0x80

#define CMD_READ      0x20
#define CMD_WRITE     0x30
#define CMD_FLUSH     0xE7
#define CMD_IDENTIFY  0xEC

static char model[41];
static uint32_t total_sectors;

/* Give the drive 400 ns to update its status after being addressed. */
static void ata_settle(void)
{
    for (int i = 0; i < 4; i++)
        inb(ATA_CTRL);
}

/* Give up on a command, so that the next one finds the drive idle. */
static int ata_reset(void)
{
    outb(ATA_CTRL, CTRL_NIEN | CTRL_SRST);
    for (int i = 0; i < 15; i++)        /* it takes 5 us to notice */
        ata_settle();
    outb(ATA_CTRL, CTRL_NIEN);
    ata_settle();
    return -1;
}

/*
 * Wait until the drive is idle and, if want is ST_DRQ, ready to transfer
 * data. By the clock, because a disk that has to spin up or a busy host
 * can take seconds; so interrupts must be on. A drive that still doesn't
 * answer is reset, or it might complete this command during the next.
 */
static int ata_wait(uint8_t want)
{
    uint32_t start = timer_ticks();
    int rc = 1;                         /* not yet */
    timer_disk_waits(1);
    while (rc > 0 && timer_ticks() - start < TIMEOUT) {
        uint8_t st = inb(ATA_STATUS);
        if (st & ST_BSY)
            continue;
        if (st & (ST_ERR | ST_DF))      /* some want to go on nevertheless */
            rc = st & ST_DRQ ? ata_reset() : -1;
        else if ((st & want) == want)
            rc = 0;
    }
    timer_disk_waits(0);
    return rc > 0 ? ata_reset() : rc;
}

/* Wait for the previous command to be over, whatever became of it. If it
 * never is, that costs this one command, but not the next. */
static int ata_select(uint8_t drive)
{
    uint32_t start = timer_ticks();
    while (inb(ATA_STATUS) & (ST_BSY | ST_DRQ))
        if (timer_ticks() - start >= TIMEOUT)
            return ata_reset();
    outb(ATA_DRIVE, drive);
    ata_settle();
    return 0;
}

int ata_init(void)
{
    outb(ATA_CTRL, CTRL_NIEN);  /* we poll, no IRQ14 */
    outb(ATA_DRIVE, 0xA0);      /* select master */
    ata_settle();

    uint8_t st = inb(ATA_STATUS);
    if (st == 0 || st == 0xFF)  /* no drive, or no controller */
        return -1;
    if (ata_select(0xA0) < 0)
        return -1;
    outb(ATA_COUNT, 0);
    outb(ATA_LBA0, 0);
    outb(ATA_LBA1, 0);
    outb(ATA_LBA2, 0);
    outb(ATA_CMD, CMD_IDENTIFY);
    ata_settle();
    if (inb(ATA_STATUS) == 0 || ata_wait(ST_DRQ) < 0)
        return -1;

    uint16_t id[256];
    insw(ATA_DATA, id, 256);

    /* Model string: words 27-46, big-endian byte pairs. */
    for (int i = 0; i < 20; i++) {
        model[i * 2]     = (char)(id[27 + i] >> 8);
        model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    model[40] = '\0';
    for (int i = 39; i >= 0 && model[i] == ' '; i--)
        model[i] = '\0';

    total_sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    return 0;
}

void ata_release(void)
{
    outb(ATA_CTRL, 0);          /* with interrupts, as the BIOS had it */
    ata_settle();
    inb(ATA_STATUS);            /* and none waiting */
}

#define MAX_COUNT 256           /* sectors in one command, sent as a 0 */

/* Start a transfer and wait until the drive is ready for the first sector. */
static int ata_start(uint8_t cmd, uint32_t lba, uint32_t count)
{
    if (lba >= (1u << 28) || count > (1u << 28) - lba ||
        ata_select((uint8_t)(0xE0 | ((lba >> 24) & 0x0F))) < 0)
        return -1;
    outb(ATA_COUNT, (uint8_t)count);
    outb(ATA_LBA0, (uint8_t)lba);
    outb(ATA_LBA1, (uint8_t)(lba >> 8));
    outb(ATA_LBA2, (uint8_t)(lba >> 16));
    outb(ATA_CMD, cmd);
    ata_settle();
    return ata_wait(ST_DRQ);
}

int ata_read(uint32_t lba, uint32_t count, void *buf)
{
    uint16_t *out = buf;

    while (count) {
        uint32_t n = count < MAX_COUNT ? count : MAX_COUNT;
        if (ata_start(CMD_READ, lba, n) < 0)
            return -1;
        lba += n;
        count -= n;
        for (;;) {
            insw(ATA_DATA, out, 256);
            out += 256;
            if (!--n)
                break;
            inb(ATA_CTRL);      /* that is long enough between sectors */
            if (ata_wait(ST_DRQ) < 0)
                return -1;
        }
    }
    return 0;
}

int ata_write(uint32_t lba, uint32_t count, const void *buf)
{
    const uint16_t *in = buf;

    while (count) {
        uint32_t n = count < MAX_COUNT ? count : MAX_COUNT;
        if (ata_start(CMD_WRITE, lba, n) < 0)
            return -1;
        lba += n;
        count -= n;
        while (n--) {
            outsw(ATA_DATA, in, 256);
            in += 256;
            inb(ATA_CTRL);
            if (ata_wait(n ? ST_DRQ : 0) < 0)
                return -1;
        }
    }
    return 0;
}

int ata_flush(void)
{
    if (ata_select(0xE0) < 0)
        return -1;
    outb(ATA_CMD, CMD_FLUSH);
    ata_settle();
    return ata_wait(0);
}

const char *ata_model(void)
{
    return model;
}

uint32_t ata_sectors(void)
{
    return total_sectors;
}
