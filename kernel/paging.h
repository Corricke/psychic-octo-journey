#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define PAGE_SIZE 4096u

/* Physical memory the kernel maps, one to one, and so can use at all. */
#define KERNEL_MAP_TOP (256u * 1024 * 1024)

/* User virtual layout: one 4 MiB page-table window. Code/data grow up
 * from USER_BASE, the stack sits at the top of the window. */
#define USER_BASE      0x40000000u
#define USER_STACK_TOP 0x40400000u
#define USER_STACK_PAGES 4
#define USER_IMAGE_MAX (0x400000u - USER_STACK_PAGES * PAGE_SIZE)
/* The heap stops one unmapped page short of the stack, so that running
 * off the end of the stack is a fault and not silent corruption. */
#define USER_HEAP_TOP  (USER_BASE + USER_IMAGE_MAX - PAGE_SIZE)

/* Device registers are mapped here, up to 4 MiB of them. */
#define DEVICE_BASE    0xF0000000u

#define PTE_P  0x001
#define PTE_W  0x002
#define PTE_U  0x004
#define PTE_PWT 0x008           /* with PCD: not cached */
#define PTE_PCD 0x010
#define PDE_PS 0x080

void paging_init(void);
uint32_t kernel_pgdir(void);
/* Is [addr, addr + len) inside the kernel's identity mapping? */
int paging_kernel_ok(uint32_t addr, uint32_t len);

/* Map the registers of a device, which are above KERNEL_MAP_TOP, into every
 * address space. Returns where, or 0 if there is no room left. */
void *paging_map_device(uint32_t phys, uint32_t len);

/* Create an empty user address space (stack pages mapped); 0 on failure. */
uint32_t paging_new_user(void);
/* Ensure a user page is mapped; returns the backing frame's physical
 * address (zeroed when fresh), or 0 on failure. */
uint32_t paging_user_page(uint32_t pgdir, uint32_t vaddr);
/* Free the pages that begin in [from, to), of the address space in use. */
void paging_drop_user(uint32_t pgdir, uint32_t from, uint32_t to);
/* Is every byte of [addr, addr + len) mapped user memory? */
int paging_user_ok(uint32_t pgdir, uint32_t addr, uint32_t len);
void paging_destroy_user(uint32_t pgdir);

#endif
