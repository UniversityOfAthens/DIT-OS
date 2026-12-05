// DIT-OS Kernel - mkdir and unlink (VFS)

#include "syscall/syscall_defs.hpp"
#include "syscall/path.hpp"
#include "fs/vfs.hpp"
#include "errno_defs.hpp"
#include <stdint.h>

namespace syscall
{

extern SyscallResult sys_mkdir_impl(const SyscallArgs* args);
extern SyscallResult sys_unlink_impl(const SyscallArgs* args);

SyscallResult sys_mkdir_impl(const SyscallArgs* args)
{
    /* mode is a POSIX mode; only the permission bits are honoured and ramfs
     * forces the file type to S_IFDIR, so a user cannot set S_IFREG here. */
    uint32_t mode = static_cast<uint32_t>(args->args[1]);
    if (args->args[1] != mode)
        return -EINVAL;

    char path[PATH_MAX];
    int len = path_from_user(path, sizeof(path),
                             static_cast<uintptr_t>(args->args[0]));
    if (len < 0)
        return len;

    return fs::vfs_mkdir(path, static_cast<int>(mode & 0777u));
}

SyscallResult sys_unlink_impl(const SyscallArgs* args)
{
    char path[PATH_MAX];
    int len = path_from_user(path, sizeof(path),
                             static_cast<uintptr_t>(args->args[0]));
    if (len < 0)
        return len;

    return fs::vfs_unlink(path);
}

} // namespace syscall
