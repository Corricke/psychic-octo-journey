#ifndef TASK_H
#define TASK_H

#include <stdint.h>
#include "fat.h"
#include "fpu.h"

/*
 * Scheduling rule: the kernel is not preemptible. A timeslice that ends
 * inside the kernel takes effect on the way back to ring 3; until then a
 * syscall (or the shell, which never leaves the kernel) keeps the CPU,
 * unless it calls task_sleep or schedule. The FAT, disk, network, heap,
 * frame and task code therefore needs no locks, as long as nothing sleeps
 * halfway through an update.
 *
 * Interrupt handlers still run at any time. They may only touch the tick
 * counter, the console input buffer, the cursor, task states and the pool
 * of random.c; code sharing those with them disables interrupts around the
 * access. The network card's wakes a task and does nothing else.
 */

#define MAX_TASKS 16
#define TASK_FDS  16
#define TASK_ARGS 256           /* as long as a shell line */

/* What a space inside quotes becomes in a program's arguments, where other
 * spaces separate words. Can't be typed, so it means nothing else. */
#define QUOTED_SPACE '\x1F'

struct file;

enum task_state {
    TASK_FREE = 0,
    TASK_READY,
    TASK_BLOCKED,               /* in task_sleep, waiting for a wakeup */
    TASK_ZOMBIE,
};

enum task_kill {
    NOT_KILLED = 0,
    KILL_USER,                  /* Ctrl-C or the kill command */
    KILL_PIPE,                  /* wrote to a pipe that nobody reads */
    KILL_FAULT,                 /* did something the CPU didn't allow */
};

struct task {
    uint32_t esp;               /* saved kernel stack pointer */
    uint32_t cr3;
    enum task_state state;
    const volatile void *chan;  /* what a blocked task is waiting for */
    uint32_t since, limit;      /* and for how many ticks from when on */
    uint8_t *kstack;            /* kmalloc'd; 0 for the boot task */
    uint32_t pgdir;             /* user page dir to free; 0 for kernel */
    uint32_t brk;               /* end of the program's heap */
    int pid;
    int job;                    /* pid of the pipeline's first process */
    int exit_code;
    int raw;                    /* reads the console key by key: RAW_ALL.. */
    volatile enum task_kill killed;     /* set: exits, not back to ring 3 */
    struct file *fds[TASK_FDS]; /* 0 stdin, 1 stdout, 2 console */
    struct file *out;           /* the output it was started with, while open */
    char cwd[NAME_SIZE];        /* the shell's when it was started */
    struct fat_hold cwd_hold;
    char name[16];
    char file[64];              /* without the directories before its name */
    char args[TASK_ARGS];
    /* Floating-point registers, while another task runs. */
    uint8_t fpu[FPU_STATE] __attribute__((aligned(16)));
};

void task_init(void);
struct task *task_current(void);
struct task *task_by_pid(int pid);
struct task *task_table(void);  /* for ps */

/* Spawn a ring-3 process from an ELF image. It gets its own references
 * to in and out. job 0 starts a new job. Returns pid or -1. */
int task_spawn_user(const char *name, const void *image, uint32_t size,
                    const char *args, struct file *in, struct file *out,
                    int job);

/* Start a task that runs fn, which never returns, in the kernel. It takes
 * turns like a program, but only when it calls schedule or sleeps, and it
 * can't be killed. 0 if there is no room for it. */
struct task *task_spawn_kernel(const char *name, void (*fn)(void));

/* Ask a task to exit: it does so the next time it would return to ring 3,
 * and is woken if it was asleep. Both are safe in interrupts. */
void task_kill(struct task *t, enum task_kill why);
int task_kill_job(int job);     /* KILL_USER; 0 if all have exited already */

void task_wait(struct task *t); /* sleep until it has exited */
void task_reap(struct task *t); /* free everything it still holds */
void task_close_files(void);    /* of the current task */
void task_exit(int code);       /* current task; does not return */

void schedule(void);            /* call with interrupts disabled */

/* Set to switch tasks at the next return to ring 3. */
extern volatile int task_resched;
void task_yield(void);          /* switch now if that is set */

/* Sleep until task_wakeup(chan), and then check the condition again: wakeups
 * are shared by everyone waiting on the same chan. If an interrupt can change
 * the condition, as for the console, have interrupts disabled from before
 * checking it, or the wakeup could come before the sleep. Those of other
 * tasks can't. Returns -1 if the task was killed, and the caller must then
 * give up and return. */
int task_sleep(const volatile void *chan);
void task_wakeup(const volatile void *chan);    /* safe in interrupts */

/* The same, but for no longer than `limit` ticks after `since`. Returns 1
 * at once when these are over. No wakeup is for chan 0. */
#define FOREVER 0xFFFFFFFF
int task_sleep_until(const volatile void *chan, uint32_t since,
                     uint32_t limit);
void task_tick(void);           /* from the timer interrupt */

#endif
