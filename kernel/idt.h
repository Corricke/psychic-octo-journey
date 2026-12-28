#ifndef IDT_H
#define IDT_H

#include <stdint.h>

struct regs {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;  /* pusha */
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
    uint32_t user_esp, user_ss;         /* only when coming from ring 3 */
};

void idt_init(void);

/* Call fn in the interrupt handler whenever this IRQ comes, or no longer
 * let it come. */
void irq_listen(int irq, void (*fn)(void));
void irq_ignore(int irq);

#endif
