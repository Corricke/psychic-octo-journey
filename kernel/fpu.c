#include <stdint.h>
#include "fpu.h"
#include "string.h"

#define CPUID_FPU  0x00000001   /* in edx */
#define CPUID_FXSR 0x01000000   /* has fxsave and fxrstor */
#define CPUID_SSE  0x02000000

#define CR0_MP 0x02
#define CR0_EM 0x04             /* no FPU: using it is an exception */
#define CR0_TS 0x08
#define CR0_NE 0x20             /* FPU errors are exceptions, not IRQ 13 */

#define CR4_OSFXSR     0x200    /* allows SSE, and fxsave to save it */
#define CR4_OSXMMEXCPT 0x400    /* SSE errors have their own exception */
#define CR4_OSXSAVE    0x40000  /* allows AVX */

static int has_fpu, has_fxsr;

void fpu_init(void)
{
    /* There is a cpuid instruction: a CPU too old for it would not have
     * got past paging_init, which needs CR4. */
    uint32_t eax = 1, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=d"(edx) : : "ebx", "ecx");
    has_fpu = (edx & CPUID_FPU) != 0;
    has_fxsr = has_fpu && (edx & CPUID_FXSR);

    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(uint32_t)(CR0_EM | CR0_TS);
    cr0 |= CR0_MP | CR0_NE | (has_fpu ? 0 : CR0_EM);
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));

    /* Programs may only use the registers that fpu_save saves, whatever
     * the BIOS has allowed: never AVX, and SSE only with fxsave. */
    uint32_t cr4;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 &= ~(uint32_t)(CR4_OSFXSR | CR4_OSXMMEXCPT | CR4_OSXSAVE);
    if (has_fxsr)
        cr4 |= CR4_OSFXSR;
    if (has_fxsr && (edx & CPUID_SSE))
        cr4 |= CR4_OSXMMEXCPT;
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));
}

/*
 * The state is in the layout of fxsave, or else of fnsave. This is the only
 * one the kernel makes up itself. Everything else it restores was saved by
 * the CPU, and so can't contain anything that the CPU would refuse.
 */
void fpu_new(void *state)
{
    uint32_t *word = state;
    memset(state, 0, FPU_STATE);
    word[0] = 0x037F;           /* control word: no exceptions, 64 bits */
    if (has_fxsr)
        word[6] = 0x1F80;       /* the same for SSE */
    else
        word[2] = 0xFFFF;       /* all registers empty */
}

/*
 * A program can leave an x87 error pending: it becomes an exception at its
 * next x87 instruction, whenever that is. But not at these two. They store
 * it with the rest, and the program finds it again when its turn comes.
 */
void fpu_save(void *state)
{
    if (has_fxsr)
        __asm__ volatile ("fxsave (%0)" : : "r"(state) : "memory");
    else if (has_fpu)
        __asm__ volatile ("fnsave (%0)" : : "r"(state) : "memory");
}

void fpu_restore(const void *state)
{
    if (!has_fpu)
        return;
    /*
     * First forget what the last program left behind. frstor would trip
     * over its pending error. And some CPUs save and restore the address
     * of the last x87 instruction only if there was an error, so this
     * program would see the other one's.
     */
    __asm__ volatile ("fninit");
    if (has_fxsr)
        __asm__ volatile ("fxrstor (%0)" : : "r"(state) : "memory");
    else
        __asm__ volatile ("frstor (%0)" : : "r"(state) : "memory");
}
