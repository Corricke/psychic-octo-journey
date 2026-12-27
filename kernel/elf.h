#ifndef ELF_H
#define ELF_H

#include <stdint.h>

/* Minimal ELF32 executable loader for user processes. *end receives the
 * first address after the program's data. */

#define ELF_INVALID   -1
#define ELF_NO_MEMORY -2

/* Returns 0 or one of the above. */
int elf_load(uint32_t pgdir, const void *image, uint32_t size,
             uint32_t *entry, uint32_t *end);

#endif
