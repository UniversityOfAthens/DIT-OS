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
     * mode. The implemented set is the access mode plus create/exclusive,
     * truncate and append; everything else would silently do nothing. */
    constexpr uint32_t ALLOWED_FLAGS = O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC |
                                       O_APPEND;
    constexpr int DEFAULT_FILE_MODE = S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;

    uint32_t flags = static_cast<uint32_t>(args->args[1]);
    if (args->args[1] != flags)
        return -EINVAL;
    if ((flags & ~ALLOWED_FLAGS) != 0)
        return -EINVAL;
    uint32_t access = flags & O_ACCMODE;
    if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR)
        return -EINVAL;
    if ((flags & O_EXCL) && !(flags & O_CREAT))
        return -EINVAL;
    if ((flags & (O_TRUNC | O_APPEND)) && access == O_RDONLY)
        return -EINVAL;

    char path[PATH_MAX];
    int len = path_from_user(path, sizeof(path),
                             static_cast<uintptr_t>(args->args[0]));
    if (len < 0)
        return len;

    if (flags & O_CREAT)
    {
        int rc = fs::vfs_create(path, DEFAULT_FILE_MODE);
        /* O_EXCL turns an existing entry into an error; otherwise opening
         * the existing file is exactly what O_CREAT without O_EXCL means. */
        if (rc < 0 && !(rc == -EEXIST && !(flags & O_EXCL)))
            return rc;
    }

    fs::file* f = fs::vfs_open(path, static_cast<int>(flags));
    if (!f)
        return -ENOENT;

    /* POSIX: a directory can only be opened read-only. Without this check a
     * writable fd would be installed and only fail later, on write. */
    if (f->f_inode && (f->f_inode->i_mode & S_IFMT) == S_IFDIR &&
        access != O_RDONLY)
    {
        fs::vfs_close(f);
        return -EISDIR;
    }

    if (flags & O_TRUNC)
    {
        int rc = fs::vfs_truncate(f);
        if (rc < 0)
        {
            fs::vfs_close(f);
            return rc;
        }
    }

    int fd = fd_install(f);
    if (fd < 0)
    {
        fs::vfs_close(f);
        return fd;
    }
    return fd;
}

} // namespace syscall
