#include "heap.h"
#include "e820.h"
#include "console.h"
#include "paging.h"

/*
 * First-fit kernel heap at the start of the largest usable E820 region
 * above 1 MiB (everything below 1 MiB is the kernel image, stacks, BIOS
 * and MMIO areas). Programs get the rest of the region, so on a small
 * machine the heap takes no more than two fifths: the desktop needs more than
 * all connections and files that it has. Blocks carry a header and form a
 * singly linked list; adjacent free blocks are coalesced on free.
 */

#define HEAP_MAX_SIZE  (8u * 1024 * 1024)
#define HEAP_MIN_BASE  0x100000u
#define ALIGN_UP(x)    (((x) + 7u) & ~7u)

struct block {
    uint32_t size;              /* payload size, not counting header */
    uint32_t free;
    struct block *next;
};

static struct block *heap_head;
static uint32_t heap_total;
static uint32_t rest_start, rest_end;

void heap_init(void)
{
    uint32_t best_base = 0, best_len = 0;
    uint32_t n = E820_COUNT;

    for (uint32_t i = 0; i < n && i < 64; i++) {
        volatile struct e820_entry *e = &E820_MAP[i];
        uint64_t start = e->base, end = e->base + e->length;
        if (start < HEAP_MIN_BASE)
            start = HEAP_MIN_BASE;
        if (end > KERNEL_MAP_TOP)
            end = KERNEL_MAP_TOP;
        if (e->type == E820_USABLE && start < end && end - start > best_len) {
            best_base = (uint32_t)start;
            best_len = (uint32_t)(end - start);
        }
    }

    if (!best_len) {
        console_puts("heap: no usable memory above 1 MiB\n");
        return;
    }
    rest_end = best_base + best_len;
    best_base = ALIGN_UP(best_base);
    heap_total = (best_len / 5 * 2) & ~7u;
    if (heap_total > HEAP_MAX_SIZE)
        heap_total = HEAP_MAX_SIZE;
    rest_start = best_base + heap_total;

    heap_head = (struct block *)best_base;
    heap_head->size = heap_total - sizeof(struct block);
    heap_head->free = 1;
    heap_head->next = 0;
}

void heap_get_rest(uint32_t *start, uint32_t *end)
{
    *start = rest_start;
    *end = rest_end;
}

void *kmalloc(size_t size)
{
    if (!heap_head || size == 0 || size > heap_total)
        return 0;
    size = ALIGN_UP(size);

    for (struct block *b = heap_head; b; b = b->next) {
        if (!b->free || b->size < size)
            continue;
        /* Split if the remainder can hold a header and a minimal block. */
        if (b->size >= size + sizeof(struct block) + 8) {
            struct block *rest =
                (struct block *)((uint8_t *)(b + 1) + size);
            rest->size = b->size - size - sizeof(struct block);
            rest->free = 1;
            rest->next = b->next;
            b->size = size;
            b->next = rest;
        }
        b->free = 0;
        return b + 1;
    }
    return 0;
}

void *kmalloc_aligned(size_t size, size_t align)
{
    size_t p = (size_t)kmalloc(size + align);
    return p ? (void *)((p + align - 1) / align * align) : 0;
}

void kfree(void *ptr)
{
    if (!ptr)
        return;
    struct block *b = (struct block *)ptr - 1;
    b->free = 1;

    /* Coalesce runs of free blocks. */
    for (struct block *p = heap_head; p; p = p->next) {
        while (p->free && p->next && p->next->free) {
            p->size += sizeof(struct block) + p->next->size;
            p->next = p->next->next;
        }
    }
}

void heap_get_stats(struct heap_stats *st)
{
    st->total = heap_total;
    st->used = 0;
    st->free = 0;
    st->largest_free = 0;
    st->blocks = 0;
    for (struct block *b = heap_head; b; b = b->next) {
        st->blocks++;
        if (b->free) {
            st->free += b->size;
            if (b->size > st->largest_free)
                st->largest_free = b->size;
        } else {
            st->used += b->size;
        }
    }
}
