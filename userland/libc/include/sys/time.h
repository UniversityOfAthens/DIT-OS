#ifndef USERLAND_LIBC_SYS_TIME_H
#define USERLAND_LIBC_SYS_TIME_H

// DIT-OS libc - interval timers
//
// struct timeval/itimerval mirror kernel/include/syscall/time_abi.hpp. Only
// ITIMER_REAL is implemented: expiry sends SIGALRM. Wrappers return 0 or a
// raw negative errno; failures also set errno.

#include <time.h>

struct timeval
{
    int tv_sec;
    int tv_usec;
};

struct itimerval
{
    struct timeval it_interval;
    struct timeval it_value;
};

#define ITIMER_REAL 0

DIT_STATIC_ASSERT(sizeof(struct timeval) == 8,
                  "struct timeval is part of the syscall ABI");
DIT_STATIC_ASSERT(offsetof(struct timeval, tv_usec) == 4,
                  "struct timeval tv_usec offset is part of the syscall ABI");
DIT_STATIC_ASSERT(sizeof(struct itimerval) == 16,
                  "struct itimerval is part of the syscall ABI");
DIT_STATIC_ASSERT(offsetof(struct itimerval, it_value) == 8,
                  "struct itimerval it_value offset is part of the syscall ABI");

static inline int setitimer(int which, const struct itimerval* new_value,
                            struct itimerval* old_value)
{
    return dit_syscall(SYS_setitimer, (unsigned int)which,
                       (unsigned int)new_value, (unsigned int)old_value, 0, 0);
}

static inline int getitimer(int which, struct itimerval* current)
{
    return dit_syscall(SYS_getitimer, (unsigned int)which,
                       (unsigned int)current, 0, 0, 0);
}

#endif // USERLAND_LIBC_SYS_TIME_H
