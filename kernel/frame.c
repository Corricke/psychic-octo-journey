#include "frame.h"
#include "heap.h"
#include "string.h"

/* Frames come from the part of the main memory region that the heap left. */

#define FRAME_SIZE     4096u
#define FRAMES_MAX     16384u               /* up to 64 MiB of frames */

static uint32_t base;
static uint32_t count;
static uint8_t bitmap[FRAMES_MAX / 8];
static uint32_t free_frames;

void frame_init(void)
{
    uint32_t end;
    heap_get_rest(&base, &end);
    base = (base + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1);
    if (base >= end)
        return;
    count = (end - base) / FRAME_SIZE;
    if (count > FRAMES_MAX)
        count = FRAMES_MAX;
    free_frames = count;
}

uint32_t frame_alloc(void)
{
    for (uint32_t i = 0; i < count; i++) {
        if (!(bitmap[i / 8] & (1u << (i % 8)))) {
            bitmap[i / 8] |= (uint8_t)(1u << (i % 8));
            free_frames--;
            uint32_t phys = base + i * FRAME_SIZE;
            memset((void *)phys, 0, FRAME_SIZE);
            return phys;
        }
    }
    return 0;
}

void frame_free(uint32_t phys)
{
    if (phys < base)
        return;
    uint32_t i = (phys - base) / FRAME_SIZE;
    if (i >= count || !(bitmap[i / 8] & (1u << (i % 8))))
        return;
    bitmap[i / 8] &= (uint8_t)~(1u << (i % 8));
    free_frames++;
}

uint32_t frame_free_count(void)
{
    return free_frames;
}
