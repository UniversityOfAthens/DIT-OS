#ifndef USERLAND_LIBC_SYS_SHM_H
#define USERLAND_LIBC_SYS_SHM_H

// DIT-OS libc - System V shared memory
//
// The kernel picks attachment addresses (shmaddr must be NULL) and only
// read/write attachments are implemented (shmflg must be 0). There is no uid
// model: mode bits are ignored. Wrappers return the raw result or a negative
// errno; failures also set errno.

#include <syscall.h>

#define IPC_PRIVATE 0
#define IPC_CREAT 01000
#define IPC_EXCL 02000
#define IPC_RMID 0

/* Create or look up a segment; returns its id (>= 0) or a negative errno. */
static inline int shmget(int key, unsigned int size, int flags)
{
    return dit_syscall(SYS_shmget, (unsigned int)key, size, (unsigned int)flags,
                       0, 0);
}

/* Attach the segment; returns its address or a negative errno cast to a
 * pointer (check `(int)addr < 0`, like mmap()). */
static inline void* shmat(int shmid, const void* shmaddr, int shmflg)
{
    return (void*)(unsigned int)dit_syscall(SYS_shmat, (unsigned int)shmid,
                                            (unsigned int)shmaddr,
                                            (unsigned int)shmflg, 0, 0);
}

static inline int shmdt(const void* shmaddr)
{
    return dit_syscall(SYS_shmdt, (unsigned int)shmaddr, 0, 0, 0, 0);
}

/* Only IPC_RMID is implemented; buf is ignored (pass NULL). */
static inline int shmctl(int shmid, int cmd, void* buf)
{
    return dit_syscall(SYS_shmctl, (unsigned int)shmid, (unsigned int)cmd,
                       (unsigned int)buf, 0, 0);
}

#endif // USERLAND_LIBC_SYS_SHM_H
