#include "idt.h"
#include "io.h"
#include "console.h"
#include "timer.h"
#include "mouse.h"
#include "serial.h"
#include "vga.h"
#include "screen.h"
#include "task.h"
#include "syscall.h"
#include "random.h"
#include "machine.h"

struct idt_entry {
    uint16_t base_lo;
    uint16_t sel;
    uint8_t  zero;
    uint8_t  flags;
    uint16_t base_hi;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr idtp;
static uint16_t bios_masks;     /* the interrupts that the BIOS had off */

static uint16_t get_masks(void)
{
    return (uint16_t)(inb(0x21) | inb(0xA1) << 8);
}

static void set_masks(uint16_t masks)
{
    outb(0x21, (uint8_t)masks);
    outb(0xA1, (uint8_t)(masks >> 8));
}

static void (*listener[16])(void);      /* for other IRQs than below */

#define DECL_ISR(n) extern void isr##n(void);
#define ISR_LIST \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) \
    X(13) X(14) X(15) X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23) \
    X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31) X(32) X(33) X(34) \
    X(35) X(36) X(37) X(38) X(39) X(40) X(41) X(42) X(43) X(44) X(45) \
    X(46) X(47)

#define X(n) DECL_ISR(n)
ISR_LIST
#undef X
DECL_ISR(128)

static void idt_set(int n, void (*handler)(void))
{
    uint32_t base = (uint32_t)handler;
    idt[n].base_lo = base & 0xFFFF;
    idt[n].sel = 0x08;
    idt[n].zero = 0;
    idt[n].flags = 0x8E;        /* present, ring 0, 32-bit interrupt gate */
    idt[n].base_hi = (base >> 16) & 0xFFFF;
}

/* Remap the 8259 PICs so IRQs 0-15 land on vectors 32-47. */
static void pic_remap(void)
{
    bios_masks = get_masks();
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();    /* master offset 32 */
    outb(0xA1, 0x28); io_wait();    /* slave offset 40 */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();

    /* Unmask only the timer (0), keyboard (1), cascade (2), COM1 (4). */
    outb(0x21, (uint8_t)~0x17);
    outb(0xA1, 0xFF);
}

/* The timer (IRQ 0) and the cascade (2) are for both. All others that the
 * kernel has on wait in the PICs until it's back: a key would go to the
 * BIOS, and a device that the BIOS doesn't know would never be quiet. */
uint16_t irq_lend(void)
{
    uint16_t masks = get_masks();
    set_masks(bios_masks | (~masks & ~0x05));
    return masks;
}

void irq_take_back(uint16_t masks)
{
    set_masks(masks);
}

static void pic_mask(int irq, int off)
{
    uint16_t port = irq < 8 ? 0x21 : 0xA1;
    uint8_t bit = (uint8_t)(1 << irq % 8);
    outb(port, off ? inb(port) | bit : inb(port) & (uint8_t)~bit);
}

void irq_listen(int irq, void (*fn)(void))
{
    uint32_t flags = irq_save();
    listener[irq] = fn;
    pic_mask(irq, 0);
    irq_restore(flags);
}

void irq_ignore(int irq)
{
    pic_mask(irq, 1);
}

static const char *exception_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow",
    "bound range", "invalid opcode", "device not available",
    "double fault", "coprocessor overrun", "invalid TSS",
    "segment not present", "stack fault", "general protection",
    "page fault", "reserved", "floating-point error", "alignment check",
    "machine check", "SSE floating-point error", "virtualization",
    "control protection", "reserved", "reserved", "reserved", "reserved",
    "reserved", "reserved", "hypervisor", "VMM communication", "security",
    "reserved",
};

/* From the keyboard or the serial port themselves: nothing else may work any
 * more. Any other key could just be one of a text that somebody was typing. */
static void wait_for_enter(void)
{
    __asm__ volatile ("cli");
    for (int key = 0; key != '\r' && key != '\n'; ) {
        if (inb(COM1 + 5) & 0x01)
            key = inb(COM1);
        int status = inb(0x64);
        if ((status & 0x01) && inb(0x60) == 0x1C && !(status & 0x20))
            key = '\r';         /* (0x20: it is from the mouse) */
    }
}

static void dispatch(struct regs *r)
{
    if (r->int_no < 32) {
        if ((r->cs & 3) == 3) {
            __asm__ volatile ("sti");   /* to miss no input meanwhile */
            /* First: its own screen would take the message along. */
            console_release(task_current());
            console_alert("%s in '%s' (pid %d) at %p -- killed",
                          exception_names[r->int_no], task_current()->name,
                          task_current()->pid, r->eip);
            task_current()->killed = KILL_FAULT;
            task_exit(-1);      /* does not return */
        }
        uint32_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        timer_tone(0);
        console_panic();
        kprintf("\nPANIC: exception %u (%s), err=%x, eip=%p\n",
                r->int_no, exception_names[r->int_no], r->err_code, r->eip);
        kprintf("eax=%p ebx=%p ecx=%p edx=%p\nesi=%p edi=%p ebp=%p esp=%p\n"
                "cr2=%p eflags=%p task='%s'\n",
                r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi, r->ebp,
                (uint32_t)&r->user_esp, cr2, r->eflags, task_current()->name);
        kprintf("\nThis is a mistake in OctoOS, not yours. What was saved is "
                "on the disk.\nPress Enter to start again.\n");
        wait_for_enter();
        machine_restart();
    }

    if (r->int_no == 128) {
        r->eax = (uint32_t)syscall_dispatch(r);
        return;
    }

    random_stir(r->eip);
    switch (r->int_no) {
    case 32:
        timer_tick();
        task_tick();
        vga_tick();
        screen_tick();
        serial_irq();           /* for input that had to wait there */
        task_resched = 1;
        break;
    case 36:
        serial_irq();
        break;
    default:
        if (listener[r->int_no - 32])
            listener[r->int_no - 32]();
        break;
    }

    if (r->int_no >= 40)
        outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void isr_handler(struct regs *r)
{
    dispatch(r);

    /* Only the way back to ring 3 is a preemption point: see task.h. */
    __asm__ volatile ("cli");
    if ((r->cs & 3) == 3) {
        if (task_resched)
            schedule();
        if (task_current()->killed)
            task_exit(-1);
    }
}

void idt_init(void)
{
    pic_remap();

#define X(n) idt_set(n, isr##n);
    ISR_LIST
#undef X

    idt_set(128, isr128);
    idt[128].flags = 0xEE;      /* DPL 3 so ring 3 can int 0x80 */

    idtp.limit = sizeof(idt) - 1;
    idtp.base = (uint32_t)idt;
    __asm__ volatile ("lidt %0" : : "m"(idtp));

    listener[1] = ps2_irq;      /* it's on already */

    /* A key pressed during boot would sit in the controller, and its next
     * interrupt only comes after somebody reads it. */
    for (int i = 0; i < 16 && (inb(0x64) & 0x01); i++)
        inb(0x60);
    __asm__ volatile ("sti");
}
