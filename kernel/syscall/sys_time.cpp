// DIT-OS Kernel - sys_nanosleep, sys_setitimer, sys_getitimer
//
// Time is measured in PIT ticks (dev::TIMER_HZ). nanosleep() blocks on the
// scheduler's sleep queue; setitimer(ITIMER_REAL) arms a per-task tick
// deadline whose expiry sends SIGALRM from the timer IRQ.

#include "syscall/syscall_defs.hpp"
#include "syscall/syscall_numbers.hpp"
#include "syscall/time_abi.hpp"
#include "sched/sched.hpp"
#include "mm/uaccess.hpp"
#include "dev/timer.hpp"
#include "arch/x86_64/irqflags.hpp"
#include "errno_defs.hpp"
#include <stdint.h>

namespace syscall
{

namespace
{

/* Deadlines are compared as signed 32-bit differences (now - deadline), so a
 * request must stay below 2^31 ticks (~248 days). Saturating there keeps
 * every deadline on the near side of the comparison. */
constexpr uint32_t MAX_TICKS = 0x7FFFFFFFu;
constexpr uint32_t USEC_PER_TICK = USEC_PER_SEC / dev::TIMER_HZ;
constexpr uint32_t NSEC_PER_TICK = NSEC_PER_SEC / dev::TIMER_HZ;

/* Saturating add: a request beyond ~248 days is clamped, not wrapped. */
uint32_t add_ticks(uint32_t base, uint32_t extra)
{
    if (base > MAX_TICKS - extra)
        return MAX_TICKS;
    return base + extra;
}

/* Seconds/nanoseconds to ticks, rounding up so a non-zero request never
 * returns immediately. Rejects negative and out-of-range fields. Kept to
 * 32-bit arithmetic: 64-bit division would pull in libgcc. */
bool timespec_to_ticks(const Timespec& ts, uint32_t* ticks)
{
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= NSEC_PER_SEC)
        return false;
    if (static_cast<uint32_t>(ts.tv_sec) > MAX_TICKS / dev::TIMER_HZ)
    {
        *ticks = MAX_TICKS;
        return true;
    }
    uint32_t value = static_cast<uint32_t>(ts.tv_sec) * dev::TIMER_HZ;
    uint32_t nsec = static_cast<uint32_t>(ts.tv_nsec);
    uint32_t extra = (nsec + NSEC_PER_TICK - 1) / NSEC_PER_TICK;
    *ticks = add_ticks(value, extra);
    return true;
}

void ticks_to_timespec(uint32_t ticks, Timespec* ts)
{
    ts->tv_sec = static_cast<int32_t>(ticks / dev::TIMER_HZ);
    ts->tv_nsec = static_cast<int32_t>((ticks % dev::TIMER_HZ) * NSEC_PER_TICK);
}

bool timeval_to_ticks(const Timeval& tv, uint32_t* ticks)
{
    if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= USEC_PER_SEC)
        return false;
    if (static_cast<uint32_t>(tv.tv_sec) > MAX_TICKS / dev::TIMER_HZ)
    {
        *ticks = MAX_TICKS;
        return true;
    }
    uint32_t value = static_cast<uint32_t>(tv.tv_sec) * dev::TIMER_HZ;
    uint32_t usec = static_cast<uint32_t>(tv.tv_usec);
    uint32_t extra = (usec + USEC_PER_TICK - 1) / USEC_PER_TICK;
    *ticks = add_ticks(value, extra);
    return true;
}

void ticks_to_timeval(uint32_t ticks, Timeval* tv)
{
    tv->tv_sec = static_cast<int32_t>(ticks / dev::TIMER_HZ);
    tv->tv_usec = static_cast<int32_t>((ticks % dev::TIMER_HZ) * USEC_PER_TICK);
}

/* Fill @out from the current task's real-time timer. IRQs disabled. */
void current_itimer(sched::Task* task, Itimerval* out)
{
    out->it_interval.tv_sec = 0;
    out->it_interval.tv_usec = 0;
    out->it_value.tv_sec = 0;
    out->it_value.tv_usec = 0;
    ticks_to_timeval(task->itimer_interval, &out->it_interval);
    if (task->itimer_next == 0)
        return;
    int32_t left = static_cast<int32_t>(task->itimer_next - dev::timer_ticks());
    if (left < 0)
        left = 0;
    ticks_to_timeval(static_cast<uint32_t>(left), &out->it_value);
}

} // namespace

SyscallResult sys_nanosleep_impl(const SyscallArgs* args)
{
    /* Bound pointers while still 64-bit: truncation must not turn a value
     * outside the address space into a valid-looking user pointer. */
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX))
        return -EFAULT;
    uintptr_t user_req = static_cast<uintptr_t>(args->args[0]);
    uintptr_t user_rem = static_cast<uintptr_t>(args->args[1]);

    Timespec req;
    if (mm::copy_from_user(&req, user_req, sizeof(req)) < 0)
        return -EFAULT;
    if (user_rem && !mm::user_range_ok(user_rem, sizeof(Timespec)))
        return -EFAULT;

    uint32_t ticks = 0;
    if (!timespec_to_ticks(req, &ticks))
        return -EINVAL;

    uint32_t remaining = 0;
    uint32_t flags = arch::irq_save();
    int r = sched::sleep_ticks(ticks, &remaining);
    arch::irq_restore(flags);

    /* On a caught signal POSIX reports the time left; a handler that kills
     * the task never reaches user space to read it, which is harmless. */
    if (r == -EINTR && user_rem)
    {
        Timespec rem;
        ticks_to_timespec(remaining, &rem);
        if (mm::copy_to_user(user_rem, &rem, sizeof(rem)) < 0)
            return -EFAULT;
    }
    return r;
}

SyscallResult sys_setitimer_impl(const SyscallArgs* args)
{
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[2] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t which = static_cast<uint32_t>(args->args[0]);
    uintptr_t user_new = static_cast<uintptr_t>(args->args[1]);
    uintptr_t user_old = static_cast<uintptr_t>(args->args[2]);
    if (which != ITIMER_REAL)
        return -EINVAL;

    Itimerval in;
    bool have_new = user_new != 0;
    uint32_t value_ticks = 0;
    uint32_t interval_ticks = 0;
    if (have_new)
    {
        if (mm::copy_from_user(&in, user_new, sizeof(in)) < 0)
            return -EFAULT;
        if (!timeval_to_ticks(in.it_value, &value_ticks) ||
            !timeval_to_ticks(in.it_interval, &interval_ticks))
            return -EINVAL;
    }
    if (user_old && !mm::user_range_ok(user_old, sizeof(Itimerval)))
        return -EFAULT;

    Itimerval old;
    uint32_t flags = arch::irq_save();
    sched::Task* task = sched::current_task;
    if (!task)
    {
        arch::irq_restore(flags);
        return -ESRCH;
    }
    current_itimer(task, &old);
    if (have_new)
    {
        task->itimer_interval = interval_ticks;
        if (value_ticks == 0)
            task->itimer_next = 0;
        else
            task->itimer_next = dev::timer_ticks() + value_ticks;
    }
    arch::irq_restore(flags);

    if (user_old && mm::copy_to_user(user_old, &old, sizeof(old)) < 0)
        return -EFAULT;
    return 0;
}

SyscallResult sys_getitimer_impl(const SyscallArgs* args)
{
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t which = static_cast<uint32_t>(args->args[0]);
    uintptr_t user_cur = static_cast<uintptr_t>(args->args[1]);
    if (which != ITIMER_REAL)
        return -EINVAL;
    if (!mm::user_range_ok(user_cur, sizeof(Itimerval)))
        return -EFAULT;

    Itimerval cur;
    uint32_t flags = arch::irq_save();
    sched::Task* task = sched::current_task;
    if (!task)
    {
        arch::irq_restore(flags);
        return -ESRCH;
    }
    current_itimer(task, &cur);
    arch::irq_restore(flags);

    if (mm::copy_to_user(user_cur, &cur, sizeof(cur)) < 0)
        return -EFAULT;
    return 0;
}

} // namespace syscall
