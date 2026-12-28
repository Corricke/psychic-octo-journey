#ifndef PCI_H
#define PCI_H

#include <stdint.h>

/* The PCI bus: finding devices and reading how the BIOS set them up. */

struct pci_dev {
    uint8_t bus, slot, fn;
    uint16_t vendor, device;
};

#define PCI_COMMAND    0x04
#define PCI_BAR0       0x10     /* where its registers are; six in a row */
#define PCI_IRQ        0x3C

#define PCI_CMD_IO     0x001    /* answers at its I/O ports */
#define PCI_CMD_MEMORY 0x002    /* and at its memory addresses */
#define PCI_CMD_MASTER 0x004    /* may read and write memory itself */
#define PCI_CMD_NO_IRQ 0x400

uint32_t pci_read(const struct pci_dev *d, uint8_t reg);    /* reg % 4 = 0 */

/* Call found() for each device until it returns something other than 0.
 * That is the result, or 0 if it never did. */
int pci_scan(int (*found)(const struct pci_dev *d));

/* Turn on some bits of the command register, and interrupts. */
void pci_enable(const struct pci_dev *d, uint32_t bits);

/* The number of the interrupt line that the BIOS chose for the device, or
 * -1. Several devices can share one. */
int pci_irq(const struct pci_dev *d);

#endif
