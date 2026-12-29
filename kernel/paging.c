#include "paging.h"
#include "frame.h"
#include "string.h"
#include "console.h"

/*
 * The kernel runs identity-mapped: KERNEL_MAP_TOP bytes are covered with
 * 4 MiB PSE pages, supervisor-only. User processes get a copy of those
 * mappings plus one 4 KiB page table mapping their 4 MiB window at
 * USER_BASE (code/data from the bottom, stack at the top).
 */

#define IDENTITY_PDES (KERNEL_MAP_TOP >> 22)
#define USER_PDE      (USER_BASE >> 22)

static uint32_t kdir;           /* physical (== virtual, identity) */

/* One table for all address spaces, so that a device can be mapped while
 * there are processes. */
static uint32_t device_pt[1024] __attribute__((aligned(4096)));
static uint32_t device_pages;   /* in use */

void paging_init(void)
{
    kdir = frame_alloc();
    if (!kdir) {
        console_puts("PANIC: not enough memory\n");
        for (;;)
            __asm__ volatile ("cli; hlt");
    }
    uint32_t *dir = (uint32_t *)kdir;
    for (uint32_t i = 0; i < IDENTITY_PDES; i++)
        dir[i] = (i << 22) | PDE_PS | PTE_W | PTE_P;
    dir[DEVICE_BASE >> 22] = (uint32_t)device_pt | PTE_W | PTE_P;

    uint32_t cr4;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= 0x10;                /* PSE */
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));

    __asm__ volatile ("mov %0, %%cr3" : : "r"(kdir));

    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000;          /* PG */
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

uint32_t kernel_pgdir(void)
{
    return kdir;
}

int paging_kernel_ok(uint32_t addr, uint32_t len)
{
    return addr <= KERNEL_MAP_TOP && len <= KERNEL_MAP_TOP - addr;
}

void *paging_map_device(uint32_t phys, uint32_t len)
{
    uint32_t offset = phys % PAGE_SIZE;
    uint32_t pages = (offset + len + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages > 1024 - device_pages)
        return 0;
    uint32_t first = device_pages;
    for (uint32_t i = 0; i < pages; i++)
        device_pt[device_pages++] = (phys - offset + i * PAGE_SIZE) |
                                    PTE_PCD | PTE_PWT | PTE_W | PTE_P;
    return (void *)(DEVICE_BASE + first * PAGE_SIZE + offset);
}

static void free_user_pages(uint32_t pgdir)
{
    uint32_t *dir = (uint32_t *)pgdir;
    if (dir[USER_PDE] & PTE_P) {
        uint32_t *pt = (uint32_t *)(dir[USER_PDE] & ~0xFFFu);
        for (int i = 0; i < 1024; i++)
            if (pt[i] & PTE_P)
                frame_free(pt[i] & ~0xFFFu);
        frame_free((uint32_t)pt);
    }
    frame_free(pgdir);
}

uint32_t paging_new_user(void)
{
    uint32_t pgdir = frame_alloc();
    if (!pgdir)
        return 0;
    memcpy((void *)pgdir, (void *)kdir, PAGE_SIZE);

    uint32_t pt = frame_alloc();
    if (!pt) {
        frame_free(pgdir);
        return 0;
    }
    ((uint32_t *)pgdir)[USER_PDE] = pt | PTE_U | PTE_W | PTE_P;

    for (uint32_t i = 1024 - USER_STACK_PAGES; i < 1024; i++) {
        uint32_t f = frame_alloc();
        if (!f) {
            free_user_pages(pgdir);
            return 0;
        }
        ((uint32_t *)pt)[i] = f | PTE_U | PTE_W | PTE_P;
    }
    return pgdir;
}

uint32_t paging_user_page(uint32_t pgdir, uint32_t vaddr)
{
    if (vaddr < USER_BASE || vaddr >= USER_BASE + USER_IMAGE_MAX)
        return 0;

    uint32_t *pt = (uint32_t *)(((uint32_t *)pgdir)[USER_PDE] & ~0xFFFu);
    uint32_t idx = (vaddr - USER_BASE) / PAGE_SIZE;
    if (!(pt[idx] & PTE_P)) {
        uint32_t f = frame_alloc();
        if (!f)
            return 0;
        pt[idx] = f | PTE_U | PTE_W | PTE_P;
    }
    return pt[idx] & ~0xFFFu;
}

void paging_drop_user(uint32_t pgdir, uint32_t from, uint32_t to)
{
    uint32_t *pt = (uint32_t *)(((uint32_t *)pgdir)[USER_PDE] & ~0xFFFu);
    for (from = (from + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1); from < to;
         from += PAGE_SIZE) {
        uint32_t idx = (from - USER_BASE) / PAGE_SIZE;
        if (pt[idx] & PTE_P)
            frame_free(pt[idx] & ~0xFFFu);
        pt[idx] = 0;
        __asm__ volatile ("invlpg (%0)" : : "r"(from) : "memory");
    }
}

int paging_user_ok(uint32_t pgdir, uint32_t addr, uint32_t len)
{
    if (len == 0)
        return 1;
    if (addr < USER_BASE || addr >= USER_STACK_TOP ||
        len > USER_STACK_TOP - addr)
        return 0;

    const uint32_t *pt =
        (const uint32_t *)(((uint32_t *)pgdir)[USER_PDE] & ~0xFFFu);
    uint32_t last = (addr + len - 1 - USER_BASE) / PAGE_SIZE;
    for (uint32_t i = (addr - USER_BASE) / PAGE_SIZE; i <= last; i++)
        if (!(pt[i] & PTE_P))
            return 0;
    return 1;
}

void paging_destroy_user(uint32_t pgdir)
{
    free_user_pages(pgdir);
}
