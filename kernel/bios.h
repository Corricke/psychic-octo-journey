#ifndef BIOS_H
#define BIOS_H

#include <stdint.h>

/* The BIOS's disk services, for disks that OctoOS has no driver for. */

struct bios_regs {
    uint16_t ax, bx, cx, dx, si;
    uint16_t carry;             /* afterwards: it failed */
};

/* Memory that the BIOS can reach (see realmode.asm), for the caller to use.
 * The segment registers are 0 in the call. */
#define BIOS_PACKET   0x7FC0u   /* for a disk address packet */
#define BIOS_BUFFER   0x8000u
#define BIOS_BUF_SIZE 0x8000u

void bios_init(void);

/* Call INT 13h, which returns ax and the carry flag. Returns 0, or -1 if
 * the carry flag is set. For as long as that takes, only the BIOS gets
 * interrupts. Afterwards the clock is put right; keys that were pressed
 * have waited in the keyboard. */
int bios_int13(struct bios_regs *r);

#endif
