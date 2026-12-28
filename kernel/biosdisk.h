#ifndef BIOSDISK_H
#define BIOSDISK_H

#include <stdint.h>

/* The drive that the BIOS has started OctoOS from, through the BIOS. */

int biosdisk_init(void);        /* 0 on success, else says why not */
int biosdisk_read(uint32_t lba, uint32_t count, void *buf);
int biosdisk_write(uint32_t lba, uint32_t count, const void *buf);
int biosdisk_writable(void);

const char *biosdisk_model(void);
uint32_t biosdisk_sectors(void);

#endif
