#ifndef HEAP_H
#define HEAP_H

#include <stddef.h>
#include <stdint.h>

/* Find the largest usable memory region above 1 MiB that the kernel can
 * reach, and claim the first part of it for the heap. */
void heap_init(void);
/* What is left of the region, for the frame allocator. */
void heap_get_rest(uint32_t *start, uint32_t *end);

void *kmalloc(size_t size);
void kfree(void *ptr);
/* At a multiple of align, for devices. Can't be freed. */
void *kmalloc_aligned(size_t size, size_t align);

struct heap_stats {
    uint32_t total;
    uint32_t used;
    uint32_t free;
    uint32_t largest_free;
    uint32_t blocks;
};

void heap_get_stats(struct heap_stats *st);

#endif
