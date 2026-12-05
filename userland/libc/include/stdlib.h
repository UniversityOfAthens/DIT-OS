#ifndef USERLAND_LIBC_STDLIB_H
#define USERLAND_LIBC_STDLIB_H

#include <stddef.h>

void* malloc(size_t size);
void free(void* ptr);

/* Decimal conversion; stops at the first non-digit and clamps to INT_MAX on
 * overflow (enough for the utilities' counts, no errno setting needed). */
static inline int atoi(const char* s)
{
    while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
        s++;
    int sign = 1;
    if (*s == '+' || *s == '-')
    {
        if (*s == '-')
            sign = -1;
        s++;
    }
    unsigned int v = 0;
    while (*s >= '0' && *s <= '9')
    {
        unsigned int digit = (unsigned int)(*s - '0');
        if (v > (2147483647u - digit) / 10u)
        {
            v = 2147483647u;
            break;
        }
        v = v * 10u + digit;
        s++;
    }
    return sign < 0 ? -(int)v : (int)v;
}

// _exit wrapper (may be used for libc-style termination)
void _exit(int code);

#endif
