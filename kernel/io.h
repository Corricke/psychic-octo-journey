#ifndef IO_H
#define IO_H

#include <stdint.h>

static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile ("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void outw(uint16_t port, uint16_t val)
{
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint16_t inw(uint16_t port)
{
    uint16_t val;
    __asm__ volatile ("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void outl(uint16_t port, uint32_t val)
{
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t inl(uint16_t port)
{
    uint32_t val;
    __asm__ volatile ("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/* Transfer n words of 16 or 32 bits. In a virtual machine every port access is
 * slow. All that is read needs only one there, but with KVM each word that is
 * written needs one of its own: so these are the large ones. */
static inline void insw(uint16_t port, void *dst, uint32_t n)
{
    __asm__ volatile ("rep insw" : "+D"(dst), "+c"(n) : "d"(port) : "memory");
}

static inline void outsl(uint16_t port, const void *src, uint32_t n)
{
    __asm__ volatile ("rep outsl" : "+S"(src), "+c"(n) : "d"(port) : "memory");
}

/* Disable interrupts, returning the previous flags for irq_restore. */
static inline uint32_t irq_save(void)
{
    uint32_t flags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint32_t flags)
{
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory", "cc");
}

/* The CPU's clock counter. The boot sector has used it already, so there is
 * one. */
static inline uint64_t rdtsc(void)
{
    uint64_t t;
    __asm__ volatile ("rdtsc" : "=A"(t));
    return t;
}

static inline void io_wait(void)
{
    outb(0x80, 0);
}

#endif
