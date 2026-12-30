#include "console.h"
#include "gdt.h"
#include "idt.h"
#include "timer.h"
#include "heap.h"
#include "frame.h"
#include "paging.h"
#include "fpu.h"
#include "task.h"
#include "disk.h"
#include "fat.h"
#include "machine.h"
#include "shell.h"

void kmain(void)
{
    console_init();
    gdt_init();
    timer_init();
    idt_init();
    heap_init();
    frame_init();
    paging_init();
    fpu_init();
    task_init();

    console_puts(
        "\n"
        "  OctoOS " VERSION " -- a tiny operating system for x86\n"
        "  Type 'desktop' for windows and a mouse, "
        "'help' for a list of commands.\n"
        "\n");

    if (disk_init() == 0 && fat_mount() < 0)
        console_puts("fat: no FAT16 partition found\n");
    fat_free_lost();

    shell_run();
}
