// DIT-OS Kernel - Time-related syscall ABI structures
//
// These mirror userland/libc/include/time.h and sys/time.h. They cross
// int 0x80, so kernel/syscall/abi_layout.cpp pins their layout against the
// userland definitions at compile time.

#ifndef KERNEL_SYSCALL_TIME_ABI_HPP
#define KERNEL_SYSCALL_TIME_ABI_HPP

#include <stdint.h>

namespace syscall
{

/** struct timespec: seconds plus nanoseconds. */
struct Timespec
{
    int32_t tv_sec;
    int32_t tv_nsec;
};

/** struct timeval: seconds plus microseconds. */
struct Timeval
{
    int32_t tv_sec;
    int32_t tv_usec;
};

/** struct itimerval: the reload value and the next expiry. */
struct Itimerval
{
    Timeval it_interval;
    Timeval it_value;
};

constexpr int32_t NSEC_PER_SEC = 1000000000;
constexpr int32_t USEC_PER_SEC = 1000000;

/** setitimer(2) selector; only the real-time timer is implemented. */
constexpr int ITIMER_REAL = 0;

} // namespace syscall

#endif // KERNEL_SYSCALL_TIME_ABI_HPP
