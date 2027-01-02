#include "machine.h"
#include "console.h"
#include "e820.h"
#include "fat.h"
#include "frame.h"
#include "heap.h"
#include "io.h"
#include "keyboard.h"
#include "rtc.h"
#include "screen.h"
#include "settings.h"
#include "shell.h"
#include "string.h"
#include "task.h"
#include "timer.h"
#include "vga.h"

void machine_info(struct machine *m)
{
    struct datetime now;
    struct heap_stats heap;
    uint64_t memory = 0;

    memset(m, 0, sizeof(*m));
    rtc_read(&now);
    m->year = now.year;
    m->month = now.month;
    m->day = now.day;
    m->hour = now.hour;
    m->minute = now.minute;
    m->second = now.second;

    fat_space(&m->disk_total, &m->disk_free);
    m->disk_changes = fat_changes();

    for (uint32_t i = 0; i < E820_COUNT && i < 64; i++)
        if (E820_MAP[i].type == E820_USABLE)
            memory += E820_MAP[i].length;
    m->memory_total = (uint32_t)(memory / 1024);
    heap_get_stats(&heap);
    m->memory_for_programs = frame_free_count() * 4;
    m->memory_free = heap.free / 1024 + m->memory_for_programs;

    memcpy(m->version, VERSION, sizeof(VERSION));
}

int machine_setting(int which, int value)
{
    static int background = GREY_BACKGROUND, clock = CLOCK_RIGHT;
    if (which == SET_KEYBOARD)
        return keyboard_use(value);
    if (which == SET_SOUND)
        return console_sound(value);
    if (which == SET_CLOCK && value <= CLOCK_MOST) {
        if (value >= 0)
            clock = value;
        rtc_shift(clock - CLOCK_RIGHT);
        return clock;
    }
    if (which != SET_BACKGROUND || value >= BACKGROUNDS)
        return -1;
    if (value >= 0)
        background = value;
    return background;
}

/* -1 if the current task has to end as well. It isn't the shell if a program
 * asks for this. Then the shell goes on until the end, and can start more.
 * But a command of its own that writes to a file has to come to its end:
 * only then is anything of that on the disk. */
static int stop_programs(void)
{
    struct task *tasks = task_table();
    for (int left = 1; left; ) {
        left = task_current()->pgdir && shell_is_writing();
        for (int i = 0; i < MAX_TASKS; i++) {
            struct task *t = &tasks[i];
            if (t == task_current() || !t->pgdir || t->state == TASK_ZOMBIE)
                continue;
            task_kill(t, KILL_USER);
            left = 1;
        }
        if (left && task_sleep_until(0, timer_ticks(), 1) < 0)
            return -1;
    }
    return 0;
}

void machine_restart(void)
{
    /* Pulse the CPU reset line via the 8042 keyboard controller. */
    for (int i = 0; i < 100000 && inb(0x64) & 0x02; i++)
        ;
    outb(0x64, 0xFE);
    for (int i = 0; i < 100000; i++)            /* that takes a moment */
        inb(0x64);
    /* There may be none. An interrupt without a handler does it as well. */
    static const uint8_t no_idt[6];
    __asm__ volatile ("lidt %0; int3" : : "m"(no_idt));
}

static void switch_off(void)
{
    outw(0x604, 0x2000);        /* QEMU */
    outw(0xB004, 0x2000);       /* Bochs and older QEMU */
    outw(0x4004, 0x3400);       /* VirtualBox */
    /* That can take a moment. */
    for (uint32_t since = timer_ticks(); timer_ticks() - since < TIMER_HZ; )
        __asm__ volatile ("hlt");
    if (vga_column())
        console_putc('\n');
    console_puts("This computer can't switch itself off. Wait until the disk "
                 "is quiet, then\ndo it by hand.\n");
}

void machine_power(int how)
{
    screen_release(task_current());     /* what comes now is text */
    if (vga_column())
        console_putc('\n');
    console_puts(how == POWER_OFF ? "shutting down...\n" : "rebooting...\n");
    if (stop_programs() < 0)
        return;
    task_close_files();
    if (how == POWER_OFF)
        switch_off();
    else
        machine_restart();
    for (;;)
        __asm__ volatile ("cli; hlt");
}
