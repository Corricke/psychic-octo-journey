#ifndef TASK_H
#define TASK_H

#include <stdint.h>

/*
 * Scheduling rule: the kernel is not preemptible. A timeslice that ends
 * inside the kernel takes effect on the way back to ring 3; until then a
 * syscall (or the shell, which never leaves the kernel) keeps the CPU,
 * unless it calls task_sleep or schedule. The FAT, ATA, heap, frame and task code therefore needs no
 * locks, as long as nothing sleeps halfway through an update.
 *
 * Interrupt handlers still run at any time. They may only touch the tick
 * counter, the console input buffer and task states; code sharing those
 * with them disables interrupts around the access.
 */

#define MAX_TASKS 8

enum task_state {
    TASK_FREE = 0,
    TASK_READY,
    TASK_BLOCKED,               /* in task_sleep, waiting for a wakeup */
    TASK_ZOMBIE,
};

struct task {
    uint32_t esp;               /* saved kernel stack pointer */
    uint32_t cr3;
    enum task_state state;
    const volatile void *chan;  /* what a blocked task is waiting for */
    uint8_t *kstack;            /* kmalloc'd; 0 for the boot task */
    uint32_t pgdir;             /* user page dir to free; 0 for kernel */
    int pid;
    int exit_code;
    char name[16];
    char args[64];
};

void task_init(void);
struct task *task_current(void);
struct task *task_by_pid(int pid);
struct task *task_table(void);  /* for ps */

/* Spawn a ring-3 process from an ELF image. Returns pid or -1. */
int task_spawn_user(const char *name, const void *image, uint32_t size,
                    const char *args);

void task_reap(struct task *t);
void task_exit(int code);       /* current task; does not return */

void schedule(void);            /* call with interrupts disabled */

/* Set to switch tasks at the next return to ring 3. */
extern volatile int task_resched;

/* Sleep until task_wakeup(chan). Call with interrupts disabled and the
 * condition checked, then check it again on return: wakeups are shared by
 * everyone waiting on the same chan. */
void task_sleep(const volatile void *chan);
void task_wakeup(const volatile void *chan);    /* safe in interrupts */

#endif
