#ifndef USERLAND_LIBC_STRING_H
#define USERLAND_LIBC_STRING_H

/* DIT-OS libc - string and memory operations.
 *
 * Freestanding programs link the libc sources directly, so these live in the
 * header as static inline functions: no libc.a and no extra object file.
 * strcpy is deliberately absent; use strlcpy with the destination size. */

#include <stddef.h>

static inline size_t strlen(const char* s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

static inline int strcmp(const char* a, const char* b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline int strncmp(const char* a, const char* b, size_t n)
{
    while (n && *a && *a == *b)
    {
        a++;
        b++;
        n--;
    }
    if (n == 0)
        return 0;
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline char* strchr(const char* s, int c)
{
    for (;; s++)
    {
        if (*s == (char)c)
            return (char*)s;
        if (*s == '\0')
            return NULL;
    }
}

static inline char* strrchr(const char* s, int c)
{
    const char* last = NULL;
    for (;; s++)
    {
        if (*s == (char)c)
            last = s;
        if (*s == '\0')
            return (char*)last;
    }
}

/* Copy at most @cap - 1 bytes and always NUL-terminate; returns the length
 * of @src (like BSD strlcpy), so a result >= @cap means truncation. */
static inline size_t strlcpy(char* dst, const char* src, size_t cap)
{
    size_t n = 0;
    while (src[n])
        n++;
    if (cap > 0)
    {
        size_t copy = n < cap - 1 ? n : cap - 1;
        for (size_t i = 0; i < copy; i++)
            dst[i] = src[i];
        dst[copy] = '\0';
    }
    return n;
}

static inline void* memcpy(void* dst, const void* src, size_t n)
{
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

static inline void* memmove(void* dst, const void* src, size_t n)
{
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    if (d < s)
    {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    }
    else if (d > s)
    {
        for (size_t i = n; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return dst;
}

static inline void* memset(void* dst, int c, size_t n)
{
    unsigned char* d = (unsigned char*)dst;
    for (size_t i = 0; i < n; i++)
        d[i] = (unsigned char)c;
    return dst;
}

static inline int memcmp(const void* a, const void* b, size_t n)
{
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (size_t i = 0; i < n; i++)
    {
        if (x[i] != y[i])
            return (int)x[i] - (int)y[i];
    }
    return 0;
}

#endif
