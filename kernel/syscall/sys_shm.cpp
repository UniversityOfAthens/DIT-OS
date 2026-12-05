// DIT-OS Kernel - sys_shmget, sys_shmat, sys_shmdt, sys_shmctl
//
// Shared memory lives in mm/shm.cpp. These handlers only validate the
// syscall arguments and pick the caller's address space; user pointers are
// not dereferenced here (shmat returns a kernel-chosen user address).

#include "syscall/syscall_defs.hpp"
#include "syscall/syscall_numbers.hpp"
#include "sched/sched.hpp"
#include "mm/shm.hpp"
#include "errno_defs.hpp"
#include <stdint.h>

namespace syscall
{

extern SyscallResult sys_shmget_impl(const SyscallArgs* args);
extern SyscallResult sys_shmat_impl(const SyscallArgs* args);
extern SyscallResult sys_shmdt_impl(const SyscallArgs* args);
extern SyscallResult sys_shmctl_impl(const SyscallArgs* args);

namespace
{

uint32_t current_directory()
{
    return sched::current_task ? sched::current_task->page_directory : 0;
}

} // namespace

SyscallResult sys_shmget_impl(const SyscallArgs* args)
{
    /* Bound while 64-bit so a huge value cannot truncate into range. */
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[2] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t key = static_cast<uint32_t>(args->args[0]);
    uint32_t size = static_cast<uint32_t>(args->args[1]);
    uint32_t flags = static_cast<uint32_t>(args->args[2]);
    return mm::shm_get(key, size, flags);
}

SyscallResult sys_shmat_impl(const SyscallArgs* args)
{
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[2] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t shmid = static_cast<uint32_t>(args->args[0]);
    uintptr_t requested = static_cast<uintptr_t>(args->args[1]);
    uint32_t flags = static_cast<uint32_t>(args->args[2]);
    /* The kernel picks the address (the VMM mmap region) and only read/write
     * attachments exist; reject anything else rather than ignoring it. */
    if (requested != 0 || flags != 0)
        return -EINVAL;
    uint32_t directory = current_directory();
    if (!directory)
        return -ESRCH;

    uint32_t addr = 0;
    int r = mm::shm_attach(directory, shmid, &addr);
    if (r < 0)
        return r;
    return static_cast<SyscallResult>(addr);
}

SyscallResult sys_shmdt_impl(const SyscallArgs* args)
{
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t addr = static_cast<uint32_t>(args->args[0]);
    uint32_t directory = current_directory();
    if (!directory)
        return -ESRCH;
    return mm::shm_detach(directory, addr);
}

SyscallResult sys_shmctl_impl(const SyscallArgs* args)
{
    if (args->args[0] > static_cast<uint64_t>(UINT32_MAX) ||
        args->args[1] > static_cast<uint64_t>(UINT32_MAX))
        return -EINVAL;
    uint32_t shmid = static_cast<uint32_t>(args->args[0]);
    uint32_t command = static_cast<uint32_t>(args->args[1]);
    if (command != mm::IPC_RMID)
        return -EINVAL;
    return mm::shm_remove(shmid);
}

} // namespace syscall
