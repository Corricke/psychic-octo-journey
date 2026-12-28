#include "pci.h"
#include "io.h"

#define CONFIG_ADDRESS 0xCF8
#define CONFIG_DATA    0xCFC

#define CLASS_BRIDGE   0x0604   /* to another PCI bus */

static void select(const struct pci_dev *d, uint8_t reg)
{
    outl(CONFIG_ADDRESS, 0x80000000u | (uint32_t)d->bus << 16 |
                         (uint32_t)d->slot << 11 | (uint32_t)d->fn << 8 |
                         (reg & 0xFC));
}

uint32_t pci_read(const struct pci_dev *d, uint8_t reg)
{
    select(d, reg);
    return inl(CONFIG_DATA);
}

void pci_enable(const struct pci_dev *d, uint32_t bits)
{
    uint32_t cmd = pci_read(d, PCI_COMMAND);
    select(d, PCI_COMMAND);
    /* The status bits in the upper half are cleared by writing ones. */
    outl(CONFIG_DATA, (cmd & 0xFFFF & ~(uint32_t)PCI_CMD_NO_IRQ) | bits);
}

int pci_irq(const struct pci_dev *d)
{
    uint8_t irq = (uint8_t)pci_read(d, PCI_IRQ);
    return irq > 0 && irq < 16 ? irq : -1;
}

int pci_scan(int (*found)(const struct pci_dev *d))
{
    uint32_t last_bus = 0;
    for (uint32_t bus = 0; bus <= last_bus; bus++)
        for (uint32_t slot = 0; slot < 32; slot++) {
            uint32_t functions = 1;
            for (uint32_t fn = 0; fn < functions; fn++) {
                struct pci_dev d = { .bus = (uint8_t)bus,
                                     .slot = (uint8_t)slot,
                                     .fn = (uint8_t)fn };
                uint32_t id = pci_read(&d, 0);
                if ((uint16_t)id == 0xFFFF)
                    continue;   /* nobody there */
                d.vendor = (uint16_t)id;
                d.device = (uint16_t)(id >> 16);
                if (fn == 0 && pci_read(&d, 0x0C) & 0x800000)
                    functions = 8;
                if (pci_read(&d, 0x08) >> 16 == CLASS_BRIDGE) {
                    /* The highest number of the buses behind it. */
                    uint32_t behind = pci_read(&d, 0x18) >> 16 & 0xFF;
                    if (behind > last_bus)
                        last_bus = behind;
                }
                int r = found(&d);
                if (r)
                    return r;
            }
        }
    return 0;
}
