#include "task.h"
#include "paging.h"
#include "frame.h"
#include "heap.h"
#include "gdt.h"
#include "elf.h"
#include "file.h"
#include "fat.h"
#include "string.h"
#include "console.h"
#include "timer.h"
#include "io.h"

#define KSTACK_SIZE 8192

extern void ctx_switch(uint32_t *old_esp, uint32_t new_esp);
extern void user_entry(void);

static struct task tasks[MAX_TASKS];
static int current;
static int next_pid = 1;
volatile int task_resched;

void task_init(void)
{
    /* Task 0 is the boot flow (kernel shell), using the boot stack. */
    struct task *t = &tasks[0];
    t->state = TASK_READY;
    t->cr3 = kernel_pgdir();
    t->pid = next_pid++;
    memcpy(t->name, "shell", 6);
    current = 0;
}

struct task *task_current(void)
{
    return &tasks[current];
}

struct task *task_by_pid(int pid)
{
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state != TASK_FREE && tasks[i].pid == pid)
            return &tasks[i];
    return 0;
}

struct task *task_table(void)
{
    return tasks;
}

static int free_slot(void)
{
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == TASK_FREE)
            return i;
    return -1;
}

struct task *task_spawn_kernel(const char *name, void (*fn)(void))
{
    int slot = free_slot();
    uint8_t *kstack = slot < 0 ? 0 : kmalloc(KSTACK_SIZE);
    if (!kstack)
        return 0;

    uint32_t *sp = (uint32_t *)(kstack + KSTACK_SIZE);
    *--sp = 0;                      /* fn has nowhere to return to */
    *--sp = (uint32_t)fn;           /* ctx_switch's ret */
    for (int i = 0; i < 4; i++)
        *--sp = 0;                  /* ebp ebx esi edi */
    *--sp = 0x002;                  /* eflags: interrupts off */

    struct task *t = &tasks[slot];
    t->esp = (uint32_t)sp;
    t->cr3 = kernel_pgdir();
    t->kstack = kstack;
    t->pid = next_pid++;
    t->job = t->pid;
    memcpy(t->name, name, strlen(name) + 1);
    t->state = TASK_READY;
    return t;
}

/* As much of it as there is room for, but not half a character. */
static void copy_name(char *to, uint32_t size, const char *name)
{
    uint32_t n = strlen(name);
    if (n >= size)
        for (n = size - 1; n && (name[n] & 0xC0) == 0x80; n--)
            ;
    memcpy(to, name, n);
    to[n] = '\0';
}

int task_spawn_user(const char *name, const void *image, uint32_t size,
                    const char *args, struct file *in, struct file *out,
                    int job)
{
    if (strlen(args) >= TASK_ARGS) {
        console_puts("arguments too long\n");
        return -1;
    }

    int slot = free_slot();
    if (slot < 0) {
        console_puts("too many tasks\n");
        return -1;
    }

    uint32_t pgdir = paging_new_user();
    if (!pgdir) {
        console_puts("out of memory\n");
        return -1;
    }
    uint32_t entry, end;
    int rc = elf_load(pgdir, image, size, &entry, &end);
    if (rc < 0) {
        paging_destroy_user(pgdir);
        console_puts(rc == ELF_NO_MEMORY ? "out of memory\n"
                                         : "not a valid executable\n");
        return -1;
    }
    uint8_t *kstack = kmalloc(KSTACK_SIZE);
    if (!kstack) {
        paging_destroy_user(pgdir);
        console_puts("out of memory\n");
        return -1;
    }

    /*
     * Craft the initial kernel stack so that ctx_switch unwinds into
     * user_entry with an iret frame for ring 3 on top:
     *
     *   [eflags edi esi ebx ebp]  <- popped by ctx_switch
     *   [&user_entry]             <- ctx_switch's ret
     *   [eip cs eflags esp ss]    <- user_entry's iretd
     */
    uint32_t *sp = (uint32_t *)(kstack + KSTACK_SIZE);
    *--sp = SEL_UDATA;              /* ss */
    *--sp = USER_STACK_TOP;         /* esp */
    *--sp = 0x202;                  /* eflags: IF set */
    *--sp = SEL_UCODE;              /* cs */
    *--sp = entry;                  /* eip */
    *--sp = (uint32_t)user_entry;
    *--sp = 0;                      /* ebp */
    *--sp = 0;                      /* ebx */
    *--sp = 0;                      /* esi */
    *--sp = 0;                      /* edi */
    *--sp = 0x002;                  /* eflags for popfd: IF off until iretd */

    struct task *t = &tasks[slot];
    t->esp = (uint32_t)sp;
    t->cr3 = pgdir;
    t->pgdir = pgdir;
    t->kstack = kstack;
    t->brk = (end + 15) & ~15u;
    t->pid = next_pid++;
    t->job = job ? job : t->pid;
    t->fds[0] = file_ref(in);
    t->fds[1] = t->out = file_ref(out);
    t->fds[2] = file_ref(file_console());
    memcpy(t->cwd, fat_cwd(), strlen(fat_cwd()) + 1);
    fat_hold_cwd(&t->cwd_hold, "a running program works in it");
    copy_name(t->name, sizeof(t->name), name);
    for (const char *s = name; *s; s++)
        if (*s == '/')
            name = s + 1;
    copy_name(t->file, sizeof(t->file), name);
    memcpy(t->args, args, strlen(args) + 1);
    fpu_new(t->fpu);
    t->state = TASK_READY;
    return t->pid;
}

void task_reap(struct task *t)
{
    if (t->state != TASK_ZOMBIE)
        return;
    if (t->pgdir)
        paging_destroy_user(t->pgdir);
    if (t->kstack)
        kfree(t->kstack);
    memset(t, 0, sizeof(*t));
    t->state = TASK_FREE;
}

void schedule(void)
{
    int next = -1;
    task_resched = 0;
    while (next < 0) {
        for (int i = 1; i <= MAX_TASKS; i++) {
            int cand = (current + i) % MAX_TASKS;
            if (tasks[cand].state == TASK_READY) {
                next = cand;
                break;
            }
        }
        /* Nobody can run: idle right here, on the current task's kernel
         * stack, until an interrupt wakes someone up. */
        if (next < 0)
            __asm__ volatile ("sti; hlt; cli" : : : "memory");
    }
    if (next == current)
        return;

    struct task *prev = &tasks[current];
    struct task *to = &tasks[next];
    current = next;

    if (to->kstack)
        tss_set_esp0((uint32_t)to->kstack + KSTACK_SIZE);
    if (to->cr3 != prev->cr3)
        __asm__ volatile ("mov %0, %%cr3" : : "r"(to->cr3) : "memory");
    /* Not for the shell: the kernel doesn't use these registers. */
    if (prev->pgdir)
        fpu_save(prev->fpu);
    if (to->pgdir)
        fpu_restore(to->fpu);
    ctx_switch(&prev->esp, to->esp);
}

void task_yield(void)
{
    uint32_t flags = irq_save();
    if (task_resched)
        schedule();
    irq_restore(flags);
}

static int time_is_up(uint32_t since, uint32_t limit)
{
    return limit != FOREVER && timer_ticks() - since >= limit;
}

int task_sleep_until(const volatile void *chan, uint32_t since,
                     uint32_t limit)
{
    struct task *t = &tasks[current];
    uint32_t flags = irq_save();
    int rc = t->killed ? -1 : time_is_up(since, limit);
    if (!rc) {
        t->chan = chan;
        t->since = since;
        t->limit = limit;
        t->state = TASK_BLOCKED;
        schedule();
        t->chan = 0;
        rc = t->killed ? -1 : 0;
    }
    irq_restore(flags);
    return rc;
}

int task_sleep(const volatile void *chan)
{
    return task_sleep_until(chan, 0, FOREVER);
}

void task_tick(void)
{
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == TASK_BLOCKED &&
            time_is_up(tasks[i].since, tasks[i].limit))
            tasks[i].state = TASK_READY;
}

void task_wakeup(const volatile void *chan)
{
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state == TASK_BLOCKED && tasks[i].chan == chan) {
            tasks[i].state = TASK_READY;
            task_resched = 1;   /* don't make it wait out a timeslice */
        }
}

void task_kill(struct task *t, enum task_kill why)
{
    if (!t->pgdir || t->state == TASK_FREE || t->state == TASK_ZOMBIE)
        return;                 /* never the shell */
    t->killed = why;
    if (t->state == TASK_BLOCKED)
        t->state = TASK_READY;
    task_resched = 1;
}

int task_kill_job(int job)
{
    int any = 0;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].job == job && tasks[i].state != TASK_ZOMBIE) {
            task_kill(&tasks[i], KILL_USER);
            any = 1;
        }
    return any;
}

void task_wait(struct task *t)
{
    while (t->state != TASK_ZOMBIE)
        task_sleep(t);
}

void task_close_files(void)
{
    struct task *t = &tasks[current];
    for (int i = 0; i < TASK_FDS; i++) {
        struct file *f = t->fds[i];
        t->fds[i] = 0;
        if (!f)
            continue;
        /* What a stopped program was writing is incomplete. The output
         * that the shell gave it is still worth having, though. */
        if (t->killed && f != t->out)
            file_discard(f, "program stopped");
        file_close(f);
    }
}

void task_exit(int code)
{
    struct task *t = &tasks[current];

    __asm__ volatile ("sti");
    console_release(t);         /* first, or a message may go with its screen */
    if (code && t->out && t->killed != KILL_USER)
        file_failed(t->out, t->killed == KILL_FAULT);
    /* Here, not in task_reap: whoever is at the other end of a pipe has to
     * notice right away. */
    task_close_files();
    fat_release(&t->cwd_hold);

    __asm__ volatile ("cli");
    t->exit_code = code;
    t->state = TASK_ZOMBIE;
    task_wakeup(t);             /* whoever is waiting for this task */
    schedule();                 /* never picks a zombie again */
    for (;;)
        ;
}
