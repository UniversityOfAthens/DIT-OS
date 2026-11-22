// DIT-OS Kernel - sys_open (VFS)

#include "errno_defs.hpp"
#include "fs/fcntl.hpp"
#include "fs/vfs.hpp"
#include "mm/uaccess.hpp"
#include "syscall/fd.hpp"
#include "syscall/path.hpp"
#include "syscall/syscall_defs.hpp"
#include <stdint.h>

namespace syscall
{

extern SyscallResult sys_open_impl(const SyscallArgs* args);

SyscallResult sys_open_impl(const SyscallArgs* args)
{
    /* Flags are 32-bit; reject a value that would truncate into a valid
     * mode. Only the access mode is implemented: O_CREAT, O_TRUNC and the
     * rest would silently do nothing, so they are -EINVAL. */
    uint32_t flags = static_cast<uint32_t>(args->args[1]);
    if (args->args[1] != flags)
        return -EINVAL;
    if ((flags & ~static_cast<uint32_t>(O_ACCMODE)) != 0)
        return -EINVAL;
    uint32_t access = flags & O_ACCMODE;
    if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR)
        return -EINVAL;

    char path[PATH_MAX];
    int len = path_from_user(path, sizeof(path),
                             static_cast<uintptr_t>(args->args[0]));
    if (len < 0)
        return len;

    fs::file* f = fs::vfs_open(path, static_cast<int>(flags));
    if (!f)
        return -ENOENT;

    int fd = fd_install(f);
    if (fd < 0)
    {
        fs::vfs_close(f);
        return fd;
    }
    return fd;
}

} // namespace syscall
