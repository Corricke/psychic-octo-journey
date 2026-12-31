#include "../inet.h"
#include "curve.h"

void random_bytes(void *out, size_t n)
{
    unsigned char *p = out;
    unsigned x = 0;

    for (size_t i = 0; i < n; i++) {
        if (i % 4 == 0)
            x = net_random();
        p[i] = (unsigned char)(x >> i % 4 * 8);
    }
}
