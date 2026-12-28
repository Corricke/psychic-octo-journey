#include "biosdisk.h"
#include "bios.h"
#include "console.h"
#include "disk.h"
#include "heap.h"
#include "string.h"
#include "timer.h"

#define SECTOR_SIZE 512

#define FN_RESET 0x0000         /* values for ax */
#define FN_READ  0x4200
#define FN_WRITE 0x4300
#define FN_INFO  0x4800

/* In one call. The boot sector has read as many at once, so the BIOS can. */
#define MAX_COUNT (BIOS_BUF_SIZE / SECTOR_SIZE)
#define TRIES     3

struct packet {                 /* describes a transfer to the BIOS */
    uint8_t size, zero;
    uint16_t count;
    uint16_t offset, segment;
    uint32_t lba, lba_high;
};

struct info {                   /* what it says about a drive */
    uint16_t size, flags;
    uint32_t cylinders, heads, sectors;
    uint32_t total, total_high;
    uint16_t sector_size;
} __attribute__((packed));

#define PACKET (*(volatile struct packet *)BIOS_PACKET)
#define BUFFER ((uint8_t *)BIOS_BUFFER)
#define BIOS_MEMORY_KB (*(const volatile uint16_t *)0x0413)

static uint8_t drive;
static uint32_t total;          /* sectors */

/*
 * Every call costs a lot, however little it reads: with USB 1.1 one sector
 * takes about 3 ms and 8 take 6 ms. So small reads take their neighbours with
 * them, and what was read last is kept. The lines always have the same data
 * as the disk; after an error nobody knows, so they are forgotten.
 */
#define LINE   8                /* sectors; each starts at a multiple */
#define LINES  16
#define UNUSED 0xFFFFFFFF

static struct line {
    uint32_t lba;               /* where it starts, or UNUSED */
    uint32_t used;              /* when it was last read */
    uint8_t data[LINE * SECTOR_SIZE];
} *lines;

static void forget_lines(void)
{
    for (int i = 0; i < LINES; i++)
        lines[i].lba = UNUSED;
}

/* ---- commands ----------------------------------------------------------- */

static int command(uint16_t fn, uint32_t lba, uint32_t count)
{
    struct bios_regs r = { .ax = fn, .dx = drive, .si = BIOS_PACKET };
    PACKET.size = sizeof(struct packet);
    PACKET.zero = 0;
    PACKET.count = (uint16_t)count;
    PACKET.offset = 0;          /* the buffer in one segment */
    PACKET.segment = BIOS_BUFFER >> 4;
    PACKET.lba = lba;
    PACKET.lba_high = 0;
    return bios_int13(&r);
}

/*
 * A stick can be pulled out and another one put in. Some BIOSes then use
 * that under the same number, or a hard disk moves up to it, and they may not
 * even report an error. So after an error, and after a pause in which
 * somebody could have done that, nothing goes on before the disk has shown
 * the mark that it had at the start. And nothing is ever written without.
 */
static uint8_t mark[SECTOR_SIZE];
static int writable;            /* the boot sector could write the mark */
static int in_doubt;
static uint32_t last_use;

#define PAUSE   (TIMER_HZ / 2)
#define NO_DISK (-2)            /* or not the one it should be */

static int check_disk(int writing)
{
    if (!writing && !in_doubt && timer_ticks() - last_use < PAUSE)
        return 0;
    if (command(FN_READ, MARK_LBA, 1) < 0)
        return -1;
    if (memcmp(BUFFER, mark, SECTOR_SIZE) != 0) {
        console_puts("disk: this isn't the disk OctoOS was started from\n");
        return NO_DISK;
    }
    in_doubt = 0;
    return 0;
}

/*
 * Read to BUFFER, or write src from there. Things may go wrong now and then
 * on USB, so try again after a reset, like the boot sector. But not for long
 * if even the mark can't be read: the stick is gone, and a BIOS can wait 5 s
 * for it every time. Returns 0, -1 on an error, or NO_DISK.
 */
static int transfer(uint32_t lba, uint32_t count, const void *src)
{
    uint32_t start = timer_ticks();

    for (int left = TRIES; ; ) {
        int r = check_disk(src != 0);
        if (r == 0) {
            if (src)
                memcpy(BUFFER, src, count * SECTOR_SIZE);
            r = command(src ? FN_WRITE : FN_READ, lba, count);
            last_use = timer_ticks();
            if (r == 0)
                return 0;
        } else if (r == NO_DISK || timer_ticks() - start > 2 * TIMER_HZ) {
            left = 1;
            r = NO_DISK;
        }
        in_doubt = 1;
        forget_lines();
        command(FN_RESET, 0, 0);
        if (!--left)
            return r;
    }
}

/* ---- lines -------------------------------------------------------------- */

static struct line *find_line(uint32_t lba)
{
    for (int i = 0; i < LINES; i++)
        if (lines[i].lba == lba - lba % LINE)
            return &lines[i];
    return 0;
}

/* Read a sector from its line. If that isn't there, it is read from the
 * disk, in place of the one that wasn't needed for the longest time.
 * Returns what transfer does. */
static int line_read(uint32_t lba, void *out)
{
    static uint32_t clock;
    struct line *l = find_line(lba);

    if (!l) {
        uint32_t start = lba - lba % LINE;
        if (total - start < LINE)
            return -1;          /* the disk ends in the middle */
        l = lines;
        for (int i = 1; i < LINES; i++)
            if ((int32_t)(lines[i].used - l->used) < 0)
                l = &lines[i];
        int r = transfer(start, LINE, 0);
        if (r < 0)
            return r;
        memcpy(l->data, BUFFER, sizeof(l->data));
        l->lba = start;
    }
    l->used = ++clock;
    memcpy(out, l->data + lba % LINE * SECTOR_SIZE, SECTOR_SIZE);
    return 0;
}

/* ---- the driver ---------------------------------------------------------- */

int biosdisk_init(void)
{
    struct info *info = (struct info *)BUFFER;
    uint32_t part[2];           /* where the filesystem starts, its size */

    /* What the BIOS keeps at the end of this memory must not reach down to
     * the kernel's stack. No real one takes that much. */
    if (BIOS_MEMORY_KB * 1024u < 0x90000) {
        console_puts("disk: the BIOS leaves too little memory\n");
        return -1;
    }
    bios_init();
    drive = BOOT_SECTOR[BOOT_DRIVE];

    /* Whether the BIOS has these functions at all needs no asking: they
     * have loaded the kernel. */
    memset(info, 0, sizeof(*info));
    info->size = sizeof(*info);
    struct bios_regs r = { .ax = FN_INFO, .dx = drive, .si = BIOS_BUFFER };
    int known = bios_int13(&r) == 0;
    if (known && info->sector_size && info->sector_size != SECTOR_SIZE) {
        kprintf("disk: can't use sectors of %u bytes\n", info->sector_size);
        return -1;
    }
    memcpy(part, BOOT_SECTOR + BOOT_PARTS + 8, sizeof(part));
    total = part[0] + part[1];  /* at least, whatever the BIOS says */
    if (known && (info->total > total || info->total_high))
        total = info->total_high ? 0xFFFFFFFF : info->total;

    lines = kmalloc(LINES * sizeof(*lines));
    if (!lines) {
        console_puts("disk: out of memory\n");
        return -1;
    }
    memset(lines, 0, LINES * sizeof(*lines));
    forget_lines();

    for (int i = 0; i < TRIES; i++) {
        if (command(FN_READ, MARK_LBA, 1) == 0) {
            memcpy(mark, BUFFER, SECTOR_SIZE);
            /* Without the mark of this boot, another disk can look like
             * this one: most have nothing but zeros there. */
            writable = memcmp(mark, BOOT_SECTOR, MARK_SIZE) == 0;
            if (!writable)
                console_puts("disk: can't write to it, only read\n");
            return 0;
        }
        command(FN_RESET, 0, 0);
    }
    kprintf("disk: the BIOS can't read its drive %x any more\n", drive);
    return -1;
}

static int in_range(uint32_t lba, uint32_t count)
{
    return lba < total && count <= total - lba;
}

int biosdisk_read(uint32_t lba, uint32_t count, void *buf)
{
    uint8_t *out = buf;

    if (!in_range(lba, count))
        return -1;
    while (count) {
        uint32_t n = 1;
        int r = count < LINE ? line_read(lba, out) : -1;
        if (r == NO_DISK)
            return -1;
        if (r < 0) {            /* a line can have a bad sector elsewhere */
            n = count < MAX_COUNT ? count : MAX_COUNT;
            if (transfer(lba, n, 0) < 0)
                return -1;
            memcpy(out, BUFFER, n * SECTOR_SIZE);
        }
        lba += n;
        count -= n;
        out += n * SECTOR_SIZE;
    }
    return 0;
}

int biosdisk_writable(void)
{
    return writable;
}

int biosdisk_write(uint32_t lba, uint32_t count, const void *buf)
{
    const uint8_t *in = buf;

    if (!writable || !in_range(lba, count))
        return -1;
    while (count) {
        uint32_t n = count < MAX_COUNT ? count : MAX_COUNT;
        if (transfer(lba, n, in) < 0)
            return -1;
        for (uint32_t i = 0; i < n; i++) {
            struct line *l = find_line(lba + i);
            if (l)
                memcpy(l->data + (lba + i) % LINE * SECTOR_SIZE,
                       in + i * SECTOR_SIZE, SECTOR_SIZE);
        }
        lba += n;
        count -= n;
        in += n * SECTOR_SIZE;
    }
    return 0;
}

const char *biosdisk_model(void)
{
    static char model[] = "BIOS drive 00h";
    static const char hex[] = "0123456789ABCDEF";
    model[11] = hex[drive >> 4];
    model[12] = hex[drive & 0x0F];
    return model;
}

uint32_t biosdisk_sectors(void)
{
    return total;
}
