// DIT-OS Kernel - System V shared memory (see mm/shm.hpp)

#include "mm/shm.hpp"
#include "mm/vmm.hpp"
#include "arch/x86_64/paging.hpp"
#include "errno_defs.hpp"
#include <stdint.h>

namespace mm
{

namespace
{

constexpr uint32_t SHM_PAGE_SIZE = arch::PAGE_SIZE;
constexpr uint32_t SHM_FLAG_MASK = IPC_CREAT | IPC_EXCL | 0777u;

struct Segment
{
    bool used;
    bool removed; /* IPC_RMID arrived; free when refs reach 0 */
    uint32_t key;
    uint32_t size; /* requested bytes */
    uint32_t pages;
    uint32_t refs; /* attachments, including fork()-inherited ones */
    uint32_t frames[SHM_MAX_PAGES];
};

struct Attachment
{
    bool used;
    uint32_t directory;
    uint32_t addr;
    uint32_t segment;
};

static Segment s_segments[SHM_MAX_SEGMENTS];
static Attachment s_attachments[SHM_MAX_ATTACHMENTS];

void free_segment(Segment& segment)
{
    for (uint32_t i = 0; i < segment.pages; i++)
        vmm_free_frame(segment.frames[i]);
    segment = Segment{};
}

int find_attachment(uint32_t directory, uint32_t addr)
{
    for (uint32_t i = 0; i < SHM_MAX_ATTACHMENTS; i++)
    {
        const Attachment& a = s_attachments[i];
        if (a.used && a.directory == directory && a.addr == addr)
            return static_cast<int>(i);
    }
    return -1;
}

int free_attachment_slot()
{
    for (uint32_t i = 0; i < SHM_MAX_ATTACHMENTS; i++)
    {
        if (!s_attachments[i].used)
            return static_cast<int>(i);
    }
    return -1;
}

/* Drop one attachment reference to @segment and free it when it was removed
 * and nothing is attached any more. */
void release_segment(uint32_t id)
{
    if (id >= SHM_MAX_SEGMENTS)
        return;
    Segment& segment = s_segments[id];
    if (!segment.used)
        return;
    if (segment.refs > 0)
        segment.refs--;
    if (segment.removed && segment.refs == 0)
        free_segment(segment);
}

} // namespace

int shm_get(uint32_t key, uint32_t size, uint32_t flags)
{
    /* Reject before rounding: size near UINT32_MAX would wrap the page
     * count and pass the cap below. */
    if (size == 0 || size > SHM_MAX_PAGES * SHM_PAGE_SIZE ||
        (flags & ~SHM_FLAG_MASK) != 0)
        return -EINVAL;
    uint32_t pages = (size + SHM_PAGE_SIZE - 1) / SHM_PAGE_SIZE;

    bool create = key == IPC_PRIVATE || (flags & IPC_CREAT) != 0;
    if (key != IPC_PRIVATE)
    {
        for (uint32_t i = 0; i < SHM_MAX_SEGMENTS; i++)
        {
            Segment& segment = s_segments[i];
            if (!segment.used || segment.removed || segment.key != key)
                continue;
            if (flags & IPC_EXCL)
                return -EEXIST;
            /* Linux lets a smaller request attach to a bigger segment. */
            if (size > segment.size)
                return -EINVAL;
            return static_cast<int>(i);
        }
        if (!create)
            return -ENOENT;
    }

    uint32_t slot = SHM_MAX_SEGMENTS;
    for (uint32_t i = 0; i < SHM_MAX_SEGMENTS; i++)
    {
        if (!s_segments[i].used)
        {
            slot = i;
            break;
        }
    }
    if (slot == SHM_MAX_SEGMENTS)
        return -ENOSPC;

    Segment& segment = s_segments[slot];
    segment.used = true;
    segment.removed = false;
    segment.key = key;
    segment.size = size;
    segment.pages = pages;
    segment.refs = 0;
    for (uint32_t p = 0; p < pages; p++)
    {
        uint32_t frame = vmm_alloc_frame();
        if (!frame)
        {
            free_segment(segment);
            return -ENOMEM;
        }
        segment.frames[p] = frame;
    }
    return static_cast<int>(slot);
}

int shm_attach(uint32_t directory, uint32_t shmid, uint32_t* addr)
{
    if (!addr || directory == 0 || shmid >= SHM_MAX_SEGMENTS)
        return -EINVAL;
    Segment& segment = s_segments[shmid];
    if (!segment.used || segment.removed)
        return -EINVAL;
    int slot = free_attachment_slot();
    if (slot < 0)
        return -ENOMEM;

    uint32_t length = segment.pages * SHM_PAGE_SIZE;
    uint32_t base = vmm_mmap(directory, length);
    if (!base)
        return -ENOMEM;
    for (uint32_t p = 0; p < segment.pages; p++)
    {
        if (vmm_map_shared_page(directory, base + p * SHM_PAGE_SIZE,
                                segment.frames[p]) != 0)
        {
            /* Unmap the pages mapped so far and give the reserved address
             * range back (vmm_munmap skips unmapped pages). */
            (void)vmm_munmap(directory, base, length);
            return -ENOMEM;
        }
    }

    s_attachments[slot].used = true;
    s_attachments[slot].directory = directory;
    s_attachments[slot].addr = base;
    s_attachments[slot].segment = shmid;
    segment.refs++;
    *addr = base;
    return 0;
}

int shm_detach(uint32_t directory, uint32_t addr)
{
    if (directory == 0 || (addr & (SHM_PAGE_SIZE - 1)) != 0)
        return -EINVAL;
    int slot = find_attachment(directory, addr);
    if (slot < 0)
        return -EINVAL;

    Attachment& attachment = s_attachments[slot];
    uint32_t id = attachment.segment;
    uint32_t length = 0;
    if (id < SHM_MAX_SEGMENTS && s_segments[id].used)
        length = s_segments[id].pages * SHM_PAGE_SIZE;
    /* Unmap first: the frame references belong to the PTEs, and only a
     * successful detach may drop the segment's attachment reference. Keep
     * the record until the unmap succeeded so a failure leaks nothing. */
    int r = vmm_munmap(directory, addr, length);
    if (r < 0)
        return r;
    attachment = Attachment{};
    release_segment(id);
    return 0;
}

int shm_remove(uint32_t shmid)
{
    if (shmid >= SHM_MAX_SEGMENTS)
        return -EINVAL;
    Segment& segment = s_segments[shmid];
    if (!segment.used || segment.removed)
        return -EINVAL;
    segment.removed = true;
    if (segment.refs == 0)
        free_segment(segment);
    return 0;
}

bool shm_clone_attachments(uint32_t src_directory, uint32_t dst_directory)
{
    for (uint32_t i = 0; i < SHM_MAX_ATTACHMENTS; i++)
    {
        const Attachment& source = s_attachments[i];
        if (!source.used || source.directory != src_directory)
            continue;
        int slot = free_attachment_slot();
        if (slot < 0)
            return false;
        s_attachments[slot].used = true;
        s_attachments[slot].directory = dst_directory;
        s_attachments[slot].addr = source.addr;
        s_attachments[slot].segment = source.segment;
        if (source.segment < SHM_MAX_SEGMENTS &&
            s_segments[source.segment].used)
            s_segments[source.segment].refs++;
    }
    return true;
}

void shm_forget_directory(uint32_t directory)
{
    for (uint32_t i = 0; i < SHM_MAX_ATTACHMENTS; i++)
    {
        Attachment& attachment = s_attachments[i];
        if (!attachment.used || attachment.directory != directory)
            continue;
        uint32_t id = attachment.segment;
        attachment = Attachment{};
        release_segment(id);
    }
}

} // namespace mm
