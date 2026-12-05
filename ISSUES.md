# DIT-OS Issue Tracker

This file catalogs all known issues across the codebase, organized by severity.
Generated from a comprehensive audit of kernel, bootloader, userland, build system, and configuration.
Fixed issues are removed from this file; see `CHANGELOG.md` for what was fixed and when.

---

## CRITICAL — Will cause boot failure, crashes, or compile errors

None open.

---

## HIGH — Will cause build failures, incorrect behavior, or significant confusion

### H13. AHCI driver uses port I/O instead of MMIO

| Field | Value |
|-------|-------|
| **File** | `kernel/arch/x86_64/dev/ahci.cpp` |
| **Lines** | 13-15 |
| **Issue** | AHCI BAR5 is an MMIO region, not an I/O port. The code treats BAR5 as a port base and uses `arch::inl()` to read it, which will read garbage or fault. |
| **Fix** | Map BAR5's physical address and access it via `volatile uint32_t*` pointers. |

### H14. AHCI/NVMe/Floppy drivers are empty stubs

| Field | Value |
|-------|-------|
| **Files** | `kernel/arch/x86_64/dev/ahci.cpp`, `nvme.cpp`, `floppy.cpp` |
| **Issue** | No usable driver logic: AHCI reads BAR5 as an I/O port (H13) and only counts ports, NVMe's read returns `-ENOSYS`, and the floppy path issues raw commands without DMA or IRQ handling. The init stubs now return `-EINVAL`/`-ENODEV` instead of `-1` (M7), but no disk can be read through them. |
| **Fix** | Implement proper drivers or remove the stubs and their headers. |


---

## MEDIUM — Important but not blocking

### M1. Widespread use of raw `int` instead of sized types

| Field | Value |
|-------|-------|
| **Files** | Hundreds of locations across `core/printk.cpp`, `boot/main.cpp`, `console.cpp`, `vfs.cpp`, `ramfs.cpp`, `pci.cpp`, `ata.cpp`, `floppy.cpp`, `keyboard.cpp`, `sys_read.cpp`, `sys_write.cpp`, `fd.cpp` etc. |
| **Issue** | Raw `int`, `unsigned int`, `long` are used instead of `u32`/`s32`/`u16` as required by AGENTS.md type conventions. |
| **Fix** | Replace with properly-sized types per `kernel/include/types.hpp`. |

### M4. Duplicated `kstrcmp` in VFS and ramfs

| Field | Value |
|-------|-------|
| **Files** | `kernel/fs/vfs.cpp:27-37`, `kernel/fs/ramfs/ramfs.cpp:64-72` |
| **Issue** | The `kstrcmp` function is copy-pasted in two places. Code duplication. |
| **Fix** | Move to a shared header (`kernel/include/string.hpp`) or implement `strcmp` via the libk. |

### M5. Duplicate VGA putchar code in `printk.cpp` and `console.cpp`

| Field | Value |
|-------|-------|
| **Files** | `kernel/core/printk.cpp:15-35`, `kernel/core/console.cpp:15-35` |
| **Issue** | Both files contain an identical VGA putchar implementation (scroll handler, cursor positioning, VGA buffer write). The `printk.cpp` version is separate from the console layer's version. |
| **Fix** | Have `printk.cpp` delegate to `console.cpp` functions instead of duplicating them. |

### M6. `config_init()` is a no-op

| Field | Value |
|-------|-------|
| **File** | `kernel/core/config.cpp` |
| **Lines** | 11-13 |
| **Issue** | `config_init()` takes no action. Config struct `s_config` has reasonable defaults from its initializer but is never populated from the command line or boot info. |
| **Fix** | Implement actual config parsing from kernel command line or bootloader info. |

### M8. Missing `DT_*` dirent type enum in `namespace fs`

| Field | Value |
|-------|-------|
| **File** | `kernel/include/fs/dirent.hpp` |
| **Lines** | 18-26 |
| **Issue** | `DT_UNKNOWN`, `DT_FIFO`, etc. are C-style `#define` macros polluting the global namespace instead of being in `namespace fs`. |
| **Fix** | Move to `namespace fs { enum DirentType { ... }; }` or use `constexpr` constants. |

### M13. `scripts/create-disk.sh` uses magic numbers for disk layout

| Field | Value |
|-------|-------|
| **File** | `scripts/create-disk.sh` |
| **Lines** | 16-21 |
| **Issue** | Sector counts and offsets (2880, 2, 11, 37) are hardcoded instead of using named constants. Must stay in sync with `bootloader/Makefile`, `constants.inc`, and `boot.hpp`. |
| **Fix** | Derive values from a shared configuration source (e.g., a `disk_layout.sh` that reads from `boot.hpp`). |

### M15. Missing include directory referenced in build flags

| Field | Value |
|-------|-------|
| **File** | `kernel/Makefile:79`, `CMakeLists.txt:49` |
| **Issue** | Both files add `-I../include` (or `-I${CMAKE_SOURCE_DIR}/include`), but the directory `/home/qwerty/Desktop/Github/DIT-OS/include/` **does not exist**. The include path is silently ignored. |
| **Fix** | Create the directory or remove the include flag. |

### M16. `arch/x86_64/` is a misnomer — all code is 32-bit

| Field | Value |
|-------|-------|
| **Directory** | `kernel/arch/x86_64/` |
| **Issue** | The entire kernel compiles with `-m32`, uses 32-bit paging, 32-bit GDT/IDT entries, and links as `elf32-i386`. The directory is named `x86_64` which is misleading. AGENTS.md acknowledges this as a known misnomer. |
| **Fix** | Rename `arch/x86_64/` to `arch/i386/` or `arch/x86/` throughout the project. |

### M17. Kernel image is close to the `KERNEL_SECTORS` limit

| Field | Value |
|-------|-------|
| **Files** | `bootloader/src/common/constants.inc`, `bootloader/Makefile`, `kernel/arch/x86_64/boot/user_image.asm` |
| **Issue** | `KERNEL_SECTORS` is 320 (160 KiB). With the 0.4.0 `/utils` ELF and the new self-tests, `kernel.img` is about 157 KiB, leaving roughly 3 KiB. Any new embedded image or sizeable kernel feature makes `make -C bootloader all` fail on the size check (the loader would otherwise truncate the kernel). |
| **Fix** | Either shrink the embedded images (drop applets, reduce `init.bin`) or enlarge the disk layout: raise `KERNEL_SECTORS`, update stage2/loader reservations and `disk_layout` checks, and re-verify the floppy image total. |

## LOW — Cleanup, style, and minor issues

### L2. `userland/include/syscall.h` uses `int` instead of `ssize_t` for return types

| Field | Value |
|-------|-------|
| **File** | `userland/include/syscall.h` |
| **Lines** | 28-29, 39-46 |
| **Issue** | POSIX `read()`/`write()` return `ssize_t`. Using `int` could truncate values > 2 GB (theoretically on 32-bit). |

### L3. No `restrict` keyword on userland syscall buffer wrappers

| Field | Value |
|-------|-------|
| **File** | `userland/include/syscall.h` |
| **Lines** | 39-46 |
| **Issue** | POSIX `read(void *restrict buf, ...)` uses `restrict`, but the userland wrappers omit it. Prevents some compiler optimizations. |

### L4. `utoa()` has no output buffer size parameter

| Field | Value |
|-------|-------|
| **File** | `userland/libc/src/stdio/printf.c` |
| **Lines** | 21-32 |
| **Issue** | `utoa()` writes to `out` without knowing buffer capacity. Currently safe (callers pass `num_buf[16]`), but would overflow with a base-2 conversion of `uint32_t` (needs 32 chars) or a smaller output buffer. |

### L8. `pci_scan` uses `uint16_t bus` but limits loop to 256 (fits in `uint8_t`)

| Field | Value |
|-------|-------|
| **File** | `kernel/arch/x86_64/dev/pci.cpp` |
| **Line** | 49 |
| **Issue** | `uint16_t bus` wastes space. Loop bound is 256, which fits in `uint8_t`. |

### L9. `pci_find_class` reads function 0 config space twice

| Field | Value |
|-------|-------|
| **File** | `kernel/arch/x86_64/dev/pci.cpp` |
| **Lines** | 66, 68 |
| **Issue** | The outer check reads function 0 to check for device presence, then the inner loop also reads function 0. Double read. |

### L10. Missing `.gitignore` entries

| Field | Value |
|-------|-------|
| **File** | `.gitignore` |
| **Issue** | Missing entries for `*.swp`, `*.swo`, `*~`, `.DS_Store`, `.cache/`, `compile_commands.json`, `.vscode/`, `.idea/`, and `*.d` dependency files outside `build/`. |

### L12. Manual byte-zeroing instead of `memset`

| Field | Value |
|-------|-------|
| **File** | `kernel/fs/vfs.cpp:48` |
| **Issue** | Uses a manual byte-zeroing loop (`for (uint32_t i = 0; i < sizeof(dentry); i++) ((uint8_t*)d)[i] = 0;`) instead of calling a `memset` function. Kernel has `string.hpp` declaring `memset`. |

### L13. Context switch does not save/restore segment registers

| Field | Value |
|-------|-------|
| **File** | `kernel/sched/context.asm` |
| **Issue** | When kernel supports user-mode processes with different segment selectors, DS, ES, FS, GS must be saved/restored. Currently safe because all tasks run in ring 0. |

### L14. Stage2 `dap_segment` usage overwrites segment register assumptions

| Field | Value |
|-------|-------|
| **File** | `bootloader/src/stage2/stage2.asm` |
| **Line** | 444-445 |
| **Issue** | The DAP segment increment logic (`add word [dap_segment], 0x1000`) works, but assumes a particular segment setup that may not hold if other code modifies segment registers. |

### L16. `flake.nix` missing formatter and checks

| Field | Value |
|-------|-------|
| **File** | `flake.nix` |
| **Issue** | No `formatter` output (for `nix fmt`) and no `checks` (for `nix flake check`, e.g. build the disk image and boot it in QEMU). |

### L19. Stage1 stores the boot drive before setting `DS`

| Field | Value |
|-------|-------|
| **File** | `bootloader/src/stage1/stage1.asm` |
| **Issue** | `mov [boot_drive], dl` runs before `DS` is zeroed, so on a BIOS that enters with `DS != 0` the drive number is written to the wrong address and the stage2 read uses garbage. Stage1 also never normalises `CS` with a far jump. |

### L20. `core::panic` / `core::panicf` are not declared noreturn

| Field | Value |
|-------|-------|
| **File** | `kernel/include/core/panic.hpp` |
| **Issue** | Both functions halt forever but lack `KERNEL_NORETURN`, so the compiler and cppcheck treat code after them as reachable (cppcheck `nullPointerRedundantCheck` in `kernel/sched/sched.cpp`, baselined in `config/cppcheck-suppressions.txt`). |
| **Fix** | Include `core/compiler.hpp` and declare both `KERNEL_NORETURN`; drop the suppression. |

### L26. ramfs `unlink` leaks the inode and its file data

| Field | Value |
|-------|-------|
| **File** | `kernel/fs/ramfs/ramfs.cpp` (`inode_unlink`) |
| **Issue** | `unlink` removes the directory entry but never frees the inode or its `ramfs_file` data, and `s_file_count`/`s_data_bytes` never shrink. `unlink()` is now user-reachable through `SYS_unlink` and the `rm` applet, so after 64 creations (even if most were removed) `open(O_CREAT)` fails `-ENOSPC` until reboot; `MAX_RAMFS_FILES` (64), `MAX_RAMFS_DIRS` (32) and `MAX_RAMFS_DATA` (128 KiB) bound the damage. |
| **Fix** | Free the inode and data when `i_nlink` drops to zero and no file/dentry references remain; return the bytes to `s_data_bytes` and decrement `s_file_count`. |

---

## INFO — Known design decisions, planned features, or documentation gaps

### I2. Ring-3 tasks are preempted by the timer; kernel mode is not

The PIT IRQ gives each user task a 5-tick (50 ms) time slice. When it expires,
`interrupt_dispatch()` calls `sched::schedule()` on the way back to ring 3.
Kernel code (syscalls, faults, IRQ handlers) is never preempted, so the kernel
still needs no spinlocks and has no reentrancy. Signals are delivered at
syscall exit and at IRQ/exception return to ring 3. The permission model has
no UIDs: a process may signal itself and its descendants. init (PID 1)
discards signals it has no handler for.

### I3. Userland is a single standalone ring-3 image

Userland is built as standalone ELF images and entered at ring 3 through `int 0x80`. The first user task has a dedicated page directory with supervisor-only kernel mappings and user mappings for its image and stack. `fork` (copy-on-write), `execve` (static ELF32) and `waitpid` are implemented; there is no dynamic linker, no shared libraries, and no init/service supervision yet.

### I4. `config/` holds only the cppcheck suppressions

`config/cppcheck-suppressions.txt` exists for `scripts/cppcheck.sh`. The
Kconfig-based configuration system that `PROJECT_STRUCTURE.md` describes does
not exist yet; all kernel features are unconditionally compiled with hardcoded
defaults. Listed in `TODO.md`.

### I5. `tests/` directory is empty

All test infrastructure (unit tests for mm/sched/fs, integration tests, test runner) is documented in `TODO.md` as not-yet-implemented.

### I6. `tools/` subdirectories exist but are empty

`tools/build-iso/`, `tools/cross-compiler/`, `tools/mkinitrd/`, `tools/font-converter/` are empty directories. `tools/debug/` and `tools/kconfig/` are missing entirely. Documented in `TODO.md`.

### I7. `docs/`, `build/`, `iso/`, `boot/` directories don't exist but are documented

`PROJECT_STRUCTURE.md` describes these directories, but they have not been created yet.

### I8. System V shared memory trusts the segment id and has no automatic cleanup

`shmget` accepts and ignores the mode bits, and `shmat` only needs a segment
id: with no UIDs there is nothing to check against. Segments are a fixed
table (16 segments, up to 64 pages each) and are only freed by
`shmctl(IPC_RMID)` once the last attachment detaches, so a process that
creates a segment and exits without removing it leaks those frames until
reboot. `shmctl` implements only `IPC_RMID` (no `IPC_STAT`/`IPC_SET`), `shmat`
only accepts a NULL address, and a removed segment reports `-EINVAL` rather
than `-EIDRM` (the errno does not exist yet). Attachments are dropped by
`execve` (the old address space is destroyed) even though POSIX preserves
them; interval timers do survive `execve`.

### I9. Multiboot files are compiled but unused

`multiboot.asm` and `multiboot2.asm` are compiled and linked into the kernel, but the bootloader does not use Multiboot (it uses a custom stage2 instead). The headers exist for potential GRUB compatibility.

### I10. `TODO.md` has 50+ unchecked items

The TODO list documents extensive planned work including SMP, APIC, proper VFS, ext2, dynamic linker, pipe/signal infrastructure, etc.

### I11. File mode bits are stored but never enforced

`open(O_CREAT)` stores 0644, `mkdir` stores the caller's permission bits, and `stat` reports them, but there are no UIDs/GIDs and the VFS never checks access modes. A process can open or unlink anything the path resolves to, including a directory created with mode 0700. This is the existing no-permission-model design, not new to `mkdir`; enforcing it needs credentials and an access check in path lookup/open/unlink.

---

## Quick Reference by Area

| Area | Critical | High | Medium | Low/Info |
|------|----------|------|--------|----------|
| **Bootloader (ASM)** | — | — | — | L14, L19 |
| **Bootloader (C++)** | — | — | — | — |
| **Kernel (Core)** | — | — | M5, M6, M8 | L12, L20 |
| **Kernel (Sched)** | — | — | M1 | L13, I2 |
| **Kernel (FS)** | — | — | M4 | L12, L26, I11 |
| **Kernel (MM)** | — | — | — | I8 |
| **Kernel (Dev)** | — | H13, H14 | — | L8, L9 |
| **Kernel (Syscall)** | — | — | M1 | — |
| **Kernel (Arch)** | — | — | M1 | — |
| **Userland** | — | — | — | L2, L3, L4 |
| **Build System** | — | — | M13, M15 | L10, L16 |
| **Config/Tests/Tools** | — | — | — | I4, I5, I6, I7 |
| **Docs/Conventions** | — | — | M16 | I3, I9, I10 |

---

## Top 2 Most Important Fixes (remaining)

1. **H13/H14 — no working storage driver**: AHCI treats BAR5 as an I/O port
   (H13) and the AHCI/NVMe/floppy paths have no usable logic (H14); they now
   fail with specific errnos but still cannot read a disk.
2. **M8 — `DT_*` dirent types live in the global namespace**: move them into
   `namespace fs` as an enum or `constexpr` values so they cannot collide
   with other headers.
