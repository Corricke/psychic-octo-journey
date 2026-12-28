#include "disk.h"
#include "ata.h"
#include "biosdisk.h"
#include "string.h"
#include "timer.h"

/*
 * There are two drivers. The one for ATA is fast, but it only knows the
 * primary master, which on a real PC can be somebody's hard disk while
 * OctoOS runs from a USB stick. So it is used only for a disk that has the
 * mark of this boot. For all others there is the BIOS.
 */

static enum { NONE, ATA, BIOS } driver;

static int is_boot_disk(void)
{
    uint8_t sector[512];
    return ata_read(MARK_LBA, 1, sector) == 0 &&
           memcmp(sector, BOOT_SECTOR, MARK_SIZE) == 0;
}

int disk_init(void)
{
    if (ata_init() == 0 && is_boot_disk()) {
        driver = ATA;
        return 0;
    }
    ata_release();
    if (biosdisk_init() < 0)
        return -1;
    driver = BIOS;
    return 0;
}

int disk_read(uint32_t lba, uint32_t count, void *buf)
{
    timer_disk_busy(1);
    int rc = driver == ATA ? ata_read(lba, count, buf)
                           : biosdisk_read(lba, count, buf);
    timer_disk_busy(0);
    return rc;
}

int disk_write(uint32_t lba, uint32_t count, const void *buf)
{
    timer_disk_busy(1);
    int rc = driver == ATA ? ata_write(lba, count, buf)
                           : biosdisk_write(lba, count, buf);
    timer_disk_busy(0);
    return rc;
}

int disk_flush(void)
{
    timer_disk_busy(1);
    int rc = driver == ATA ? ata_flush() : 0;
    timer_disk_busy(0);
    return rc;
}

int disk_writable(void)
{
    return driver == ATA || biosdisk_writable();
}

const char *disk_model(void)
{
    return driver == ATA ? ata_model() : biosdisk_model();
}

uint32_t disk_sectors(void)
{
    return driver == ATA ? ata_sectors()
                         : driver == BIOS ? biosdisk_sectors() : 0;
}
