#ifndef DISK_H
#define DISK_H

#include <stdint.h>

/* The disk that OctoOS was started from, and never any other. Sectors have
 * 512 bytes. */

int disk_init(void);            /* 0 on success, else says why not */
int disk_read(uint32_t lba, uint32_t count, void *buf);
/* The drive may keep what is written in its memory for a while, and put it
 * on the disk in any order. After disk_flush it is there, if the driver
 * can ask for that: the BIOS can't. */
int disk_write(uint32_t lba, uint32_t count, const void *buf);
int disk_flush(void);
int disk_writable(void);        /* 0 if it can only be read */

const char *disk_model(void);
uint32_t disk_sectors(void);    /* 0 if there is no disk */

/* What the boot sector left (see boot.asm). It is still in memory as it
 * was when it wrote itself to sector MARK_LBA of the disk it came from. The
 * first MARK_SIZE bytes, with a new number in them at every boot, are how
 * to recognize that disk. */
#define BOOT_SECTOR ((const uint8_t *)0x7C00)
#define BOOT_DRIVE  8           /* offset of the BIOS's number for it */
#define BOOT_PARTS  446         /* offset of the partition table */
#define MARK_LBA    2047
#define MARK_SIZE   424

#endif
