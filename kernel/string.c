#include "string.h"

/* Large areas are cleared and copied with this, so it takes four bytes at a
 * time. */
void *memset(void *dst, int c, size_t n)
{
    void *to = dst;
    size_t fours = n / 4, rest = n % 4;
    __asm__ volatile ("rep stosl" : "+D"(to), "+c"(fours)
                      : "a"((unsigned char)c * 0x01010101u) : "memory");
    __asm__ volatile ("rep stosb" : "+D"(to), "+c"(rest)
                      : "a"((unsigned char)c) : "memory");
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    void *to = dst;
    size_t fours = n / 4, rest = n % 4;
    __asm__ volatile ("rep movsl" : "+D"(to), "+S"(src), "+c"(fours)
                      : : "memory");
    __asm__ volatile ("rep movsb" : "+D"(to), "+S"(src), "+c"(rest)
                      : : "memory");
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = a, *q = b;
    while (n--) {
        if (*p != *q)
            return *p - *q;
        p++;
        q++;
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (*s++)
        n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (uint8_t)*a - (uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && *a == *b) {
        a++;
        b++;
        n--;
    }
    return n ? (uint8_t)*a - (uint8_t)*b : 0;
}

char *strchr(const char *s, int c)
{
    for (; *s != (char)c; s++)
        if (!*s)
            return 0;
    return (char *)s;
}
