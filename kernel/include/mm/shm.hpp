// DIT-OS Kernel - System V shared memory
//
// A small fixed table of keyed segments plus a fixed table of attachments
// (address-space/address/segment). Segments are backed by frames from the
// VMM user frame pool and mapped into every attaching address space with
// PTE_SHARED, so fork() keeps them writable and shared.
//
// There is no uid model in DIT-OS: the mode bits in shmget()'s flags are
// accepted and ignored, and any process that knows a key may attach the
// segment (ISSUES.md I8). Segments are capped in number, size and
// attachments so a process cannot exhaust the frame pool.

#ifndef KERNEL_MM_SHM_HPP
#define KERNEL_MM_SHM_HPP

#include <stdint.h>

namespace mm
{

constexpr uint32_t SHM_MAX_SEGMENTS = 16;
constexpr uint32_t SHM_MAX_PAGES = 64; // 256 KiB per segment
constexpr uint32_t SHM_MAX_ATTACHMENTS = 64;

/** shmget(2) flags (Linux values; the low nine bits are mode bits). */
constexpr uint32_t IPC_CREAT = 01000;
constexpr uint32_t IPC_EXCL = 02000;
constexpr uint32_t IPC_RMID = 0;
constexpr uint32_t IPC_PRIVATE = 0;

/** Create or look up a segment. @size is rounded up to pages. Returns a
 *  non-negative segment id or -EINVAL/-ENOENT/-EEXIST/-ENOSPC/-ENOMEM. */
int shm_get(uint32_t key, uint32_t size, uint32_t flags);

/** Attach @shmid to @directory at a fresh mmap address. On success stores the
 *  address in @addr and returns 0; otherwise returns -EINVAL/-ENOMEM. */
int shm_attach(uint32_t directory, uint32_t shmid, uint32_t* addr);

/** Detach the attachment at @addr. Returns 0 or -EINVAL when no attachment
 *  of @directory lives there. */
int shm_detach(uint32_t directory, uint32_t addr);

/** IPC_RMID: mark the segment removed; its frames are freed when the last
 *  attachment detaches. Returns 0 or -EINVAL. */
int shm_remove(uint32_t shmid);

/** fork(): copy @src's attachment records to @dst and take a segment
 *  reference for each. Returns false when the attachment table is full; the
 *  caller then destroys @dst (which calls shm_forget_directory()). */
bool shm_clone_attachments(uint32_t src_directory, uint32_t dst_directory);

/** Release @directory's attachment records. Called after its PTEs were
 *  unmapped by vmm_destroy_user_directory(); frees segments removed with
 *  IPC_RMID once their last attachment is gone. */
void shm_forget_directory(uint32_t directory);

} // namespace mm

#endif // KERNEL_MM_SHM_HPP
