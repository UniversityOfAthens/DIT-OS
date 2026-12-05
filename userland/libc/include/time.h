#ifndef USERLAND_LIBC_TIME_H
#define USERLAND_LIBC_TIME_H

// DIT-OS libc - time types and nanosleep()
//
// struct timespec mirrors kernel/include/syscall/time_abi.hpp. Wrappers return
// 0 or a raw negative errno; failures also set errno.

#include <syscall.h>

struct timespec
{
    int tv_sec;
    int tv_nsec;
};

DIT_STATIC_ASSERT(sizeof(struct timespec) == 8,
                  "struct timespec is part of the syscall ABI");
DIT_STATIC_ASSERT(offsetof(struct timespec, tv_nsec) == 4,
                  "struct timespec tv_nsec offset is part of the syscall ABI");

/* Sleep for *req; on a caught signal returns -EINTR and writes the time left
 * to *rem when rem is not NULL. */
static inline int nanosleep(const struct timespec* req, struct timespec* rem)
{
    return dit_syscall(SYS_nanosleep, (unsigned int)req, (unsigned int)rem, 0,
                       0, 0);
}

#endif // USERLAND_LIBC_TIME_H
