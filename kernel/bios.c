#include "bios.h"
#include "fpu.h"
#include "idt.h"
#include "io.h"
#include "serial.h"
#include "string.h"
#include "task.h"
#include "timer.h"

#define LOW  0x7E00u            /* these two are explained in realmode.asm */
#define REGS (*(struct bios_regs *)0x7F80)

extern const void *const bios_low;
extern const uint32_t bios_low_size;
extern void bios_enter(void);

static uint8_t clean_fpu[FPU_STATE] __attribute__((aligned(16)));

void bios_init(void)
{
    memcpy((void *)LOW, bios_low, bios_low_size);
    fpu_new(clean_fpu);
    timer_measure();
}

int bios_int13(struct bios_regs *r)
{
    struct task *t = task_current();
    uint32_t flags = irq_save();

    /* A BIOS may use these registers, and must not run into an error that
     * a program has left in them. */
    if (t->pgdir)
        fpu_save(t->fpu);
    fpu_restore(clean_fpu);

    serial_hold(1);
    timer_lend();
    uint16_t masks = irq_lend();
    REGS = *r;
    bios_enter();
    *r = REGS;
    irq_take_back(masks);
    timer_take_back();
    serial_irq();               /* and who sends may go on, if there is room */

    if (t->pgdir)
        fpu_restore(t->fpu);
    irq_restore(flags);
    return r->carry ? -1 : 0;
}
