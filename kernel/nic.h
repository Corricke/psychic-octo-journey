#ifndef NIC_H
#define NIC_H

#include <stdint.h>
#include "pci.h"

/*
 * What a network card's driver does for net.c. Frames are Ethernet frames
 * without their checksum at the end. Nothing here waits or sleeps, except
 * that finding the card may take some time to reset it.
 */

#define FRAME_MIN  60           /* a shorter one has to be filled up */
#define FRAME_MAX  1514

struct nic {
    const char *name;
    uint8_t mac[6];
    int irq;                    /* or -1 if it has none */

    int (*link)(void);          /* is there a cable? */
    /* The frame is copied. -1 if there is no room for it right now. */
    int (*send)(const uint8_t *frame, uint32_t len);
    /* Take a frame, of FRAME_MAX bytes at most. Returns its length, 0 if
     * none has arrived, or -1 if it was damaged and has been dropped. */
    int (*receive)(uint8_t *frame);
    /* For the interrupt handler: did the card ask for this interrupt? If
     * so, it is quiet from now on until irq_on(). */
    int (*irq_check)(void);
    void (*irq_on)(void);
};

/* Set up the card d and turn it on. 0 if it isn't one for this driver or
 * doesn't work. It keeps memory until the machine is turned off. */
const struct nic *e1000_start(const struct pci_dev *d);
const struct nic *rtl8139_start(const struct pci_dev *d);

#endif
