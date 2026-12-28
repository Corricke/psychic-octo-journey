#ifndef ATA_H
#define ATA_H

#include <stdint.h>

/* Primary-channel master drive, LBA28, polled PIO. */

int ata_init(void);             /* 0 on success */
void ata_release(void);         /* it isn't ours: leave it to the BIOS */
int ata_read(uint32_t lba, uint32_t count, void *buf);
/* The drive may keep what is written in its memory for a while, and put it
 * on the disk in any order. After ata_flush it is there. */
int ata_write(uint32_t lba, uint32_t count, const void *buf);
int ata_flush(void);

const char *ata_model(void);
uint32_t ata_sectors(void);

#endif
