#include "lib.h"

/*
 * Uses the floating-point registers in ways that show whether every program
 * really has its own. "fpu WHAT N": the first word says what to do, the
 * number makes programs that run side by side differ.
 */

#define REGISTERS 80            /* the x87 registers: 8 of 10 bytes */

struct x87 {                    /* what fnsave stores */
    unsigned control, status, tags, ip, cs_opcode, data, ds;
    unsigned char registers[REGISTERS];
};

static int has_sse, has_fxsr;

/* A byte that depends on the program's number and on the place. */
static unsigned char pattern(int n, int i)
{
    return (unsigned char)(n * 37 + i * 11 + 1);
}

/* An error that nobody has noticed yet: the next x87 instruction will. */
static void leave_error_pending(void)
{
    static const unsigned short control = 0x037B;       /* no 1/0 */
    __asm__ volatile ("fninit; fldcw %0; fld1; fldz; fdivrp" : : "m"(control));
}

/* Must come before anything else touches the FPU. */
static int clean(void)
{
    static struct x87 is;
    static unsigned char xmm[128];
    unsigned mxcsr = 0x1F80;
    int bad = 0;

    __asm__ volatile ("fnsave %0" : "=m"(is));
    if (has_sse)
        __asm__ volatile (
            "movups %%xmm0, 0(%1); movups %%xmm1, 16(%1)\n"
            "movups %%xmm2, 32(%1); movups %%xmm3, 48(%1)\n"
            "movups %%xmm4, 64(%1); movups %%xmm5, 80(%1)\n"
            "movups %%xmm6, 96(%1); movups %%xmm7, 112(%1)\n"
            "stmxcsr %0" : "=m"(mxcsr) : "r"(xmm) : "memory");

    if ((is.control & 0xFFFF) != 0x037F || (is.status & 0xFFFF) != 0 ||
        (is.tags & 0xFFFF) != 0xFFFF || mxcsr != 0x1F80) {
        printf("clean: control %x status %x tags %x mxcsr %x\n", is.control,
               is.status, is.tags, mxcsr);
        bad = 1;
    }
    /* Where the last instruction was and what it worked on. With KVM on some
     * AMD processors, addresses in Linux can turn up here. */
    if (is.ip >> 24 == 0x40 || is.data >> 24 == 0x40) {
        printf("clean: another program's ip %x data %x\n", is.ip, is.data);
        bad = 1;
    }
    for (int i = 0; i < REGISTERS; i++)
        bad |= is.registers[i];
    for (int i = 0; i < 128; i++)
        bad |= xmm[i];
    puts(bad ? "clean: FAILED\n" : "clean: ok\n");
    return bad != 0;
}

static void load(const struct x87 *x, const unsigned char *xmm, unsigned mxcsr)
{
    __asm__ volatile ("fninit; frstor %0" : : "m"(*x));
    if (has_sse)
        __asm__ volatile (
            "movups 0(%1), %%xmm0; movups 16(%1), %%xmm1\n"
            "movups 32(%1), %%xmm2; movups 48(%1), %%xmm3\n"
            "movups 64(%1), %%xmm4; movups 80(%1), %%xmm5\n"
            "movups 96(%1), %%xmm6; movups 112(%1), %%xmm7\n"
            "ldmxcsr %0" : : "m"(mxcsr), "r"(xmm), "m"(*(char (*)[128])xmm));
}

/* Fill all registers and check again and again that they are still the
 * same, after system calls and after other programs had the CPU. */
static int hold(int n)
{
    static struct x87 want, is;
    static unsigned char xmm[128], xmm_is[128];
    static const unsigned short roundings[] = { 0, 0x400, 0x800, 0xC00 };
    /* All errors masked, and one of the ways to round. */
    unsigned mxcsr = 0x1F80 | (unsigned)roundings[n % 4] << 3, mxcsr_is = mxcsr;
    unsigned start = ticks(), rounds = 0;

    want.control = 0x037F | roundings[n % 4];
    want.status = (unsigned)(n % 8) << 11;      /* which one is the top */
    for (int i = 0; i < REGISTERS; i++)
        want.registers[i] = pattern(n, i);
    for (int i = 0; i < 128; i++)
        xmm[i] = xmm_is[i] = pattern(n, i + 100);

    while (ticks() - start < 200) {
        load(&want, xmm, mxcsr);
        switch (rounds++ % 3) {
        case 0:
            yield();
            break;
        case 1:
            for (volatile int i = 0; i < 3000000; i++)
                ;
            break;
        case 2:
            write(1, "", 0);
            getargs((char *)&is, 100);
            /* The BIOS may use them, too, if it does this. */
            close(open("/fpu.txt", O_WRONLY));
        }
        __asm__ volatile ("fnsave %0" : "=m"(is));
        if (has_sse)
            __asm__ volatile (
                "movups %%xmm0, 0(%1); movups %%xmm1, 16(%1)\n"
                "movups %%xmm2, 32(%1); movups %%xmm3, 48(%1)\n"
                "movups %%xmm4, 64(%1); movups %%xmm5, 80(%1)\n"
                "movups %%xmm6, 96(%1); movups %%xmm7, 112(%1)\n"
                "stmxcsr %0" : "=m"(mxcsr_is) : "r"(xmm_is) : "memory");
        if (((is.control ^ want.control) & 0xFFFF) ||
            ((is.status ^ want.status) & 0x3800) || mxcsr_is != mxcsr ||
            memcmp(is.registers, want.registers, REGISTERS) != 0 ||
            memcmp(xmm_is, xmm, 128) != 0) {
            printf("hold %d: FAILED in round %u\n", n, rounds);
            return 1;
        }
    }
    printf("hold %d: ok\n", n);
    return 0;
}

/* Random numbers, from calculations that are exact if nothing disturbs them:
 * n = n * 16807 % (2^31 - 1), and with SSE n = (n * 1021 + 7) % 4096. The
 * test does the same with whole numbers. */
static int sum(int n)
{
    double factor = 16807, modulus = 2147483647, x = n;
    static const float sse[6][4] = {
        { 1021, 1021, 1021, 1021 }, { 7, 7, 7, 7 },
        { 1 / 4096.0f, 1 / 4096.0f, 1 / 4096.0f, 1 / 4096.0f },
        /* Subtract this, round to nearest, and it is rounded down. */
        { .5f - 1 / 8192.0f, .5f - 1 / 8192.0f, .5f - 1 / 8192.0f,
          .5f - 1 / 8192.0f },
        { 12582912, 12582912, 12582912, 12582912 },
        { 4096, 4096, 4096, 4096 },
    };
    int count = 400000;
    __asm__ volatile (
        "fldl %3; fldl %0\n"
        "1: fmull %2\n"
        "2: fprem; fnstsw %%ax; testb $4, %%ah; jnz 2b\n"
        "dec %1; jnz 1b\n"
        "fstpl %0; fstp %%st(0)"
        : "+m"(x), "+r"(count) : "m"(factor), "m"(modulus) : "eax");

    float y[4] = { (float)n, (float)(n + 1), (float)(n + 2), (float)(n + 3) };
    count = 2000000;
    if (has_sse)
        __asm__ volatile (
            "movups (%1), %%xmm0\n"
            "movups 0(%2), %%xmm1; movups 16(%2), %%xmm2\n"
            "movups 32(%2), %%xmm3; movups 48(%2), %%xmm4\n"
            "movups 64(%2), %%xmm5; movups 80(%2), %%xmm6\n"
            "1: mulps %%xmm1, %%xmm0; addps %%xmm2, %%xmm0\n"
            "movaps %%xmm0, %%xmm7; mulps %%xmm3, %%xmm7\n"
            "subps %%xmm4, %%xmm7; addps %%xmm5, %%xmm7\n"
            "subps %%xmm5, %%xmm7; mulps %%xmm6, %%xmm7\n"
            "subps %%xmm7, %%xmm0\n"
            "dec %0; jnz 1b\n"
            "movups %%xmm0, (%1)"
            : "+r"(count) : "r"(y), "r"(sse) : "memory");
    printf("sum %d: %d %d %d %d %d\n", n, (int)x, (int)y[0], (int)y[1],
           (int)y[2], (int)y[3]);
    return 0;
}

/* Load all kinds of nonsense, and let the kernel save and restore it. */
static int junk(int n)
{
    static unsigned char data[512] __attribute__((aligned(16)));
    static unsigned char image[512] __attribute__((aligned(16)));
    unsigned seed = (unsigned)n, start = ticks(), mask = 0;
    if (has_fxsr) {
        __asm__ volatile ("fxsave %0" : "=m"(image));
        mask = has_sse ? *(unsigned *)(image + 28) : 0;
        if (!mask && has_sse)
            mask = 0xFFBF;
    }
    while (ticks() - start < 100) {
        for (int i = 0; i < 512; i++) {
            seed = seed * 1103515245 + 12345;
            data[i] = (unsigned char)(seed >> 16);
        }
        /* Other bits here are an error at once. */
        *(unsigned *)(data + 24) &= mask;
        __asm__ volatile ("fninit");
        switch (seed >> 24 & 3) {
        case 0:
            __asm__ volatile ("fldenv %0" : : "m"(data));
            break;
        case 1:
            if (has_fxsr) {
                __asm__ volatile ("fxrstor %0" : : "m"(data));
                break;
            }
            /* fall through */
        default:
            __asm__ volatile ("frstor %0" : : "m"(data));
        }
        if (seed >> 26 & 1)
            yield();
        else
            for (volatile int i = 0; i < 100000; i++)
                ;
    }
    printf("junk %d: ok\n", n);
    return 0;
}

int main(const char *args)
{
    char what[16];
    const char *rest = next_word(args, what, sizeof(what));
    int n = rest && *rest ? *rest - '0' : 0;
    unsigned eax = 1, edx;

    __asm__ volatile ("cpuid" : "+a"(eax), "=d"(edx) : : "ebx", "ecx");
    has_fxsr = edx >> 24 & 1;
    has_sse = has_fxsr && (edx >> 25 & 1);

    if (strcmp(what, "clean") == 0)
        return clean();
    if (strcmp(what, "hold") == 0)
        return hold(n);
    if (strcmp(what, "sum") == 0)
        return sum(n);
    if (strcmp(what, "junk") == 0)
        return junk(n);
    if (strcmp(what, "dirty") == 0) {
        /* Leave as much as possible behind. */
        static struct x87 x;
        static unsigned char xmm[128];
        memset(&x, 0x5A, sizeof(x));
        memset(xmm, 0x5A, sizeof(xmm));
        x.control = 0x0C7F;
        load(&x, xmm, 0x7FBF);
        __asm__ volatile ("fninit; fldl %0; fld1" : : "m"(xmm));
        return 0;
    }

    /* The rest makes an error. */
    if (strcmp(what, "error") == 0) {
        leave_error_pending();
        __asm__ volatile ("fwait");
    } else if (strcmp(what, "pending") == 0 || strcmp(what, "late") == 0) {
        /* Other programs run between the error and its discovery. */
        unsigned start = ticks();
        leave_error_pending();
        while (ticks() - start < 100)
            yield();
        if (*what == 'l')
            __asm__ volatile ("fwait");
    } else if (strcmp(what, "sse") == 0) {
        static const unsigned mxcsr = 0x1D80;   /* no 1/0 */
        static const float numbers[4] = { 1, 1, 1, 1 };
        __asm__ volatile ("movups %1, %%xmm0; xorps %%xmm1, %%xmm1\n"
                          "ldmxcsr %0; divps %%xmm1, %%xmm0"
                          : : "m"(mxcsr), "m"(numbers));
    } else if (strcmp(what, "mxcsr") == 0) {
        static const unsigned mxcsr = 0xFFFFFFFF;
        __asm__ volatile ("ldmxcsr %0" : : "m"(mxcsr));
    } else if (strcmp(what, "fxrstor") == 0) {
        static unsigned char image[512] __attribute__((aligned(16)));
        memset(image, 0xFF, sizeof(image));
        __asm__ volatile ("fxrstor %0" : : "m"(image));
    }
    printf("%s: still alive\n", what);
    return 0;
}
