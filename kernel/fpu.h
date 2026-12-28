#ifndef FPU_H
#define FPU_H

#define FPU_STATE 512           /* bytes; must be aligned to 16 */

/*
 * The floating-point registers (x87, MMX and SSE) belong to the user
 * programs: the kernel is compiled not to touch them, so they only have to
 * be exchanged when another program gets the CPU.
 */
void fpu_init(void);
void fpu_new(void *state);      /* what a new program starts with */
void fpu_save(void *state);
void fpu_restore(const void *state);

#endif
