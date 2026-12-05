# DIT-OS — Project Structure

This document reflects the **actual** current state of the codebase.
Files listed as stubs or dead code exist on disk but are not compiled into the
current boot path.

---

## Directory Tree

```
DIT-OS/
├── .agents/
│   └── skills/<name>/SKILL.md  # Agent skills (security-audit, testing, kernel-cpp, ...)
├── .claude/
│   └── skills -> ../.agents/skills  # Same skills for Claude Code
├── .clang-format           # Clang-format config (LLVM style — does NOT match C++ guidelines)
├── .cursor/
│   └── rules/              # Thin glob-scoped pointers to .agents/skills
├── .github/
│   ├── ISSUE_TEMPLATE/
│   │   ├── bug_report.md
│   │   └── feature_request.md
│   ├── PULL_REQUEST_TEMPLATE.md
│   └── workflows/
│       ├── ci.yml          # Build, boot test (host GCC, Nix), CMake wrapper
│       ├── hello.yaml      # Example/test workflow
│       ├── lint.yml        # clang-format, shellcheck, conventions, actionlint
│       └── release.yml     # Tag-driven release (boot-tested, CHANGELOG notes)
├── .gitignore
├── AGENTS.md               # AI agent guidelines (authoritative)
├── AUTHORS.md
├── CHANGELOG.md
├── CMakeLists.txt           # Thin CMake wrapper that calls the Makefiles
├── ISSUES.md                # Generated issue tracker
├── LICENSE
├── PROJECT_STRUCTURE.md     # This file
├── README.md
├── TODO.md                  # Task tracking (50+ unchecked items)
├── flake.lock
├── flake.nix                # Nix dev shells: default (host GCC), .#cross (i686-elf)
│
├── bootloader/
│   ├── Makefile             # Top-level: builds disk.img, runs QEMU; owns the
│   │                        #   disk layout and KERNEL_SECTORS (248)
│   ├── build/               # Build output (disk.img, stage*.bin, kernel.bin, kernel.img)
│   ├── config/
│   │   └── boot.cfg         # Bootloader configuration (visual-bootloader plan)
│   ├── scripts/
│   │   ├── build.sh         #   Build bootloader
│   │   └── sign.sh          #   Sign MBR with 0xAA55
│   └── src/
│       ├── common/
│       │   └── constants.inc  # Shared assembly constants (STAGE2_LOAD=0x7E00)
│       ├── stage1/          # MBR stage1 (flat binary, 512 bytes)
│       │   ├── stage1.asm   #   Loads stage2 from disk via INT 13h
│       │   └── Makefile
│       ├── stage2/          # Stage2 — real mode menu + kernel loader
│       │   ├── stage2.asm   #   The whole stage2: menu, geometry probe (H20),
│       │   │                #   retrying reads (L24), loader + kernel loads
│       │   └── Makefile     #   Builds stage2.asm flat binary
│       └── loader/          # Loader — protected mode, loads kernel ELF
│           ├── loader.asm   #   A20, GDT, ELF parsing, kernel jump (ACTIVE)
│           └── Makefile
│
├── config/                  # No Kconfig system yet
│   └── cppcheck-suppressions.txt  # cppcheck false positives + tracked baseline
│
├── docs/                    # EMPTY — no documentation yet
│
├── initrd/                  # EMPTY — no initrd yet
│
├── iso/                     # EMPTY — no ISO generation yet
│
├── kernel/
│   ├── Makefile             # Builds kernel ELF, compiles userland sources
│   ├── main.cpp             # LEGACY — dead code, not compiled
│   ├── kernel.asm           # LEGACY — dead code, not compiled
│   ├── build/               # Object files
│   │
│   ├── include/             # Kernel headers (~80 files)
│   │   ├── types.hpp        #   kernel::u8, kernel::u16, etc.
│   │   ├── types.h          #   C-compat u8, u16 in global NS (DUAL SYSTEM)
│   │   ├── kernel.hpp       #   Umbrella -> core/kernel.hpp
│   │   ├── kernel.h         #   C-style declarations (conflicts with arch/serial.h)
│   │   ├── stdint.hpp       #   Freestanding C++ wrappers
│   │   ├── stddef.hpp
│   │   ├── stdbool.hpp
│   │   ├── stdlib.hpp
│   │   ├── string.hpp
│   │   ├── limits.hpp
│   │   ├── ctype.hpp
│   │   ├── math.hpp
│   │   ├── assert.hpp
│   │   ├── errno.hpp
│   │   ├── errno_defs.hpp       # Errno constants (missing ENOSYS=38)
│   │   ├── config.hpp
│   │   ├── kconfig.hpp
│   │   ├── kconfig_defaults.hpp
│   │   ├── arch/
│   │   │   ├── io.h             # DUPLICATE outb() — compile error
│   │   │   ├── serial.h         # Conflicting serial_init declaration
│   │   │   └── x86_64/          # Architecture headers (GDT, IDT, PIC, APIC, etc.)
│   │   ├── core/                # Panic, printk, console, config, cmdline, etc.
│   │   ├── dev/                 # Device driver interfaces
│   │   ├── fs/                  # VFS interfaces (vfs, inode, dentry, file, stat, etc.)
│   │   ├── graphics/            # VGA, framebuffer, font, color, terminal
│   │   ├── lib/                 # EMPTY — no lib headers yet
│   │   ├── mm/                  # PMM, VMM, kmalloc, slab, page, memblock
│   │   ├── sched/               # Task, sched, process, thread, signal, timer
│   │   └── syscall/             # Syscall dispatch, numbers, table, trace
│   │
│   ├── core/                    # Core kernel subsystems
│   │   ├── kernel.cpp           #   kernel_main() entry point
│   │   ├── panic.cpp            #   Kernel panic
│   │   ├── printk.cpp           #   printf to VGA + serial
│   │   ├── kassert.cpp          #   Runtime assertions
│   │   ├── console.cpp          #   Console abstraction (duplicates VGA code from printk)
│   │   ├── version.cpp          #   Version string
│   │   ├── config.cpp           #   CONFIG INIT IS NO-OP
│   │   ├── cmdline.cpp          #   Command line parsing
│   │   ├── logo.cpp             #   Boot logo
│   │   ├── modules.cpp          #   Module stub
│   │   ├── symbols.cpp          #   Symbol table stub
│   │   └── Makefile
│   │
│   ├── arch/
│   │   └── x86_64/              # ALL CODE IS 32-BIT i386 (naming is wrong)
│   │       ├── boot/            # Kernel entry point (entry.asm, multiboot headers)
│   │       │   ├── entry.asm    #   First code: BSS clear, call init
│   │       │   ├── main.cpp     #   kernel_early_init, GDT/IDT/serial setup
│   │       │   ├── init.cpp     #   kernel_init() — subsystem initialization
│   │       │   ├── linker.ld    #   Linker script (load at 0x100000)
│   │       │   ├── multiboot.asm    # Multiboot1 header
│   │       │   ├── multiboot2.asm   # Multiboot2 header
│   │       │   ├── trampoline.asm   # SMP trampoline
│   │       │   └── Makefile
│   │       ├── cpu/             # CPU initialization
│   │       │   ├── gdt.cpp/asm  #   GDT setup
│   │       │   ├── idt.cpp/asm  #   IDT + interrupt dispatch (UB at line 52)
│   │       │   ├── tss.cpp/asm  #   Task State Segment
│   │       │   ├── pic.cpp/asm  #   PIC (8259A)
│   │       │   ├── apic.cpp     #   APIC bootstrap (disabled)
│   │       │   ├── lapic.cpp    #   Local APIC (disabled)
│   │       │   ├── ioapic.cpp   #   I/O APIC (disabled)
│   │       │   ├── smp.cpp/asm  #   SMP bootstrap (disabled)
│   │       │   ├── msr.cpp/asm  #   Model Specific Registers
│   │       │   ├── cpuid.cpp/asm#   CPU feature detection
│   │       │   ├── control.cpp/asm  # Control registers
│   │       │   ├── mtrr.cpp     #   MTRR support
│   │       │   ├── pat.cpp      #   Page Attribute Table
│   │       │   ├── arch.cpp     #   arch_init() dispatcher
│   │       │   └── cpufeatures.cpp
│   │       ├── mm/              # Memory management
│   │       │   ├── pmm.cpp      #   Physical Memory Manager (bitmap)
│   │       │   ├── vmm.cpp      #   Virtual Memory Manager (demand paging, COW, mmap)
│   │       │   ├── shm.cpp      #   System V shared memory (shmget/shmat/shmdt/shmctl)
│   │       │   ├── paging.cpp/asm   # Paging helpers
│   │       │   ├── heap.cpp     #   Bump allocator (kfree is no-op)
│   │       │   ├── early_mm.cpp #   Early memory init
│   │       │   ├── memblock.cpp #   Memory block tracking
│   │       │   ├── slab.cpp     #   Slab allocator stub
│   │       │   ├── dma.cpp      #   DMA allocator stub
│   │       │   ├── tlb.asm      #   TLB flushing
│   │       │   └── mtrr.asm
│   │       ├── dev/             # Device drivers
│   │       │   ├── serial.cpp   #   Serial port (COM1-4)
│   │       │   ├── keyboard.cpp #   PS/2 keyboard
│   │       │   ├── mouse.cpp    #   PS/2 mouse
│   │       │   ├── timer.cpp    #   PIT timer
│   │       │   ├── rtc.cpp      #   CMOS RTC
│   │       │   ├── pci.cpp      #   PCI bus enumeration
│   │       │   ├── ata.cpp      #   ATA PIO
│   │       │   ├── ahci.cpp     #   AHCI STUB (uses port I/O, wrong)
│   │       │   ├── nvme.cpp     #   NVMe STUB
│   │       │   └── floppy.cpp   #   Floppy STUB
│   │       ├── graphics/
│   │       │   ├── vga.cpp      #   VGA text mode
│   │       │   └── framebuffer.cpp  # Basic framebuffer
│   │       ├── serial.cpp       # LEGACY — not compiled
│   │       └── printk.cpp       # LEGACY — not compiled
│   │
│   ├── fs/                      # Filesystem
│   │   ├── vfs.cpp              #   VFS: path resolution, open/read/write/readdir
│   │   ├── pipe.cpp             #   Anonymous pipes (pipe(2))
│   │   └── ramfs/               #   RAM filesystem (in-memory)
│   │       ├── ramfs.cpp/hpp
│   │       └── inode.cpp
│   │
│   ├── sched/                   # Scheduler
│   │   ├── sched.cpp            #   Round-robin scheduler, wait queues
│   │   ├── task.cpp             #   Task creation and kernel stacks
│   │   ├── context.asm          #   Context switch
│   │   ├── pid.cpp              #   PID allocation
│   │   ├── idle.cpp             #   Idle task
│   │   ├── init_task.cpp        #   Init task creator
│   │   ├── shell.cpp            #   Kernel serial shell (bootstrap)
│   │   ├── fork.cpp             #   fork(): copy-on-write clone
│   │   ├── exit.cpp             #   Task exit
│   │   ├── signal.cpp           #   Signals: dispositions, masks, delivery, job control
│   │   └── mutex.cpp            #   Mutex (struct not exported — dead code)
│   │
│   ├── syscall/                 # System calls
│   │   ├── syscall.cpp          #   Dispatcher
│   │   ├── syscall_table.cpp    #   Dispatch table
│   │   ├── syscall_trace.cpp    #   Trace stubs
│   │   ├── syscall_wrappers.cpp #   Kernel-internal wrappers
│   │   ├── userland_syscall_cwrap.cpp  # User-to-syscall glue (NO pointer validation)
│   │   ├── fd.cpp               #   File descriptor tables (dup/dup2, stdio console)
│   │   ├── tty.cpp              #   Console TTY: modes, ISIG, foreground group
│   │   ├── path.cpp             #   Path resolution against the working directory
│   │   ├── sys_read.cpp         #   read()
│   │   ├── sys_write.cpp        #   write()
│   │   ├── sys_open.cpp         #   open()
│   │   ├── sys_close.cpp        #   close()
│   │   ├── sys_fs.cpp           #   mkdir(), unlink()
│   │   ├── sys_stat.cpp         #   stat(), fstat()
│   │   ├── sys_exit.cpp         #   exit()
│   │   ├── sys_getpid.cpp       #   getpid()
│   │   ├── sys_getdents.cpp     #   getdents()
│   │   ├── sys_kill.cpp         #   kill() (process or group)
│   │   ├── sys_signal.cpp       #   sigaction, sigprocmask, sigpending, sigsuspend
│   │   ├── sys_proc.cpp         #   setpgid, getpgid
│   │   ├── sys_pipe.cpp         #   pipe, dup, dup2
│   │   ├── sys_cwd.cpp          #   chdir, getcwd
│   │   ├── sys_mem.cpp          #   brk, mmap, munmap
│   │   ├── sys_time.cpp         #   nanosleep, setitimer, getitimer
│   │   ├── sys_shm.cpp          #   shmget, shmat, shmdt, shmctl
│   │   ├── abi_layout.cpp       #   Kernel/user struct layout static asserts
│   │   └── sys_fork.cpp         #   fork() (copy-on-write)
│   │
│   ├── mm/                      # EMPTY — MM is in arch/x86_64/mm/
│   ├── lib/                     # EMPTY
│   ├── src/                     # EMPTY
│   └── userland/                # Stale .o files (copied from ../userland)
│
├── scripts/
│   ├── build.sh                 # Build kernel + bootloader + disk image
│   ├── cppcheck.sh              # Static-analysis gate (used by CI)
│   ├── create-disk.sh           # Create floppy disk image (dd)
│   ├── run-qemu.sh              # Run QEMU (serial stdio, 32MB)
│   └── qemu-test.sh             # QEMU integration test (used by CI)
│
├── tests/                       # EMPTY — no tests yet
│
├── tools/                       # All subdirectories are EMPTY
│   ├── build-iso/
│   ├── cross-compiler/
│   ├── font-converter/
│   └── mkinitrd/
│
└── userland/
    ├── README.md
    ├── include/
    │   └── syscall.h            # Syscall numbers + inline wrappers
    ├── crt0.asm                 # C runtime + signal restorer trampoline
    ├── bin/
    │   ├── init.c               # Init process: kernel self-test, then the shell
    │   ├── greeter.c            # Second program (/greeter): execve + "read" mode
    │   └── utils.c              # Multicall applets, seeded as /utils
    ├── shell/
    │   ├── main.c               # Job-control shell: programs, pipelines, &, jobs/fg/bg
    │   └── readline.c           # Line editor with tab completion
    └── libc/
        ├── include/
        │   ├── stdio.h          # printf declaration
        │   ├── stdlib.h         # exit, malloc, atoi
        │   ├── string.h         # strlen/strcmp/strlcpy/mem* (static inline)
        │   ├── unistd.h         # STD*_FILENO and POSIX type names
        │   ├── fcntl.h          # O_* flags and open()
        │   ├── signal.h         # POSIX signals: sigaction, masks, raise, pause
        │   ├── errno.h          # Error numbers (same as the kernel)
        │   ├── time.h           # struct timespec, nanosleep()
        │   ├── sys/types.h      # ssize_t, pid_t, off_t, mode_t
        │   ├── sys/stat.h       # struct stat, stat()/fstat()
        │   ├── sys/time.h       # struct timeval/itimerval, setitimer/getitimer
        │   └── sys/shm.h        # shmget, shmat, shmdt, shmctl
        ├── src/
        │   ├── stdio/printf.c   # printf + utoa
        │   ├── stdlib/exit.c    # _exit() issues SYS_exit directly
        │   ├── stdlib/errno.c   # errno definition
        │   └── stdlib/malloc.c  # First-fit free list with coalescing
        └── build/               # Object files from the userland build
```

---

## Build Flow

```
stage1.asm (512B MBR, loaded by BIOS at 0x7C00)
    └── loads stage2.bin from disk (INT 13h, CHS)
        └── stage2.asm (real mode, boot menu)
            └── jumps to loader.asm (at 0x10000)
                └── enables A20, sets up GDT, enters protected mode
                    └── parses kernel ELF, loads to 0x100000
                        └── jumps to kernel_entry
                            └── kernel.arch.x86_64.boot.entry.asm
                                └── kernel_early_init (main.cpp)
                                    └── kernel_init (init.cpp)
                                        └── scheduler + shell
```

---

## Current State Summary

| Subsystem | Status |
|-----------|--------|
| **Bootloader (flat binary path)** | Working — stage1→stage2→loader→kernel chain complete; the build rejects a `kernel.img` larger than `KERNEL_SECTORS` (320). |
| **Bootloader (ELF C++ path)** | NOT WORKING — 20+ duplicate symbols, broken include paths, never compiled. |
| **Kernel core** | Working — panic, printk, assertions, GDT/IDT/PIC/serial/console init. |
| **Scheduler** | Preemptive round-robin for ring-3 tasks (5-tick/50 ms slices; kernel mode non-preemptible). COW `fork`, `execve`, `waitpid` (groups, WUNTRACED/WCONTINUED), POSIX signals with handlers, process groups and job control (stop/continue). |
| **Syscalls** | 40 numbers (0–39: files, processes, signals, memory, time, shared memory, `mkdir`/`unlink`); user memory through `copy_*_user`. |
| **VFS** | Path resolution (relative to the per-process cwd), open/read/write/readdir/mkdir/unlink for ramfs, anonymous pipes. fds 0–2 are refcounted console files. |
| **ramfs** | Working — in-memory root filesystem with create/mkdir/unlink/read/write. |
| **Memory management** | Refcounted 2 MiB user frame pool, demand paging and copy-on-write (`mm/vmm.cpp`), System V shared memory (`mm/shm.cpp`); kernel heap is first-fit with free/coalesce. |
| **Devices** | Serial, PS/2 keyboard, PIT timer, CMOS RTC, PCI enumeration, ATA PIO. AHCI/NVMe/floppy are stubs. |
| **Graphics** | VGA text mode + basic framebuffer pixel ops. |
| **Userland** | Embedded in the kernel. Init runs the self-test, then a job-control shell (programs, pipelines, `&`, `jobs`/`fg`/`bg`, `cd`/`pwd`, `cat`/`echo`/`ls`/`export`). Utility applets (`wc`, `head`, `cp`, `mkdir`, `rm`, `touch`, `sleep`, ...) share the `/utils` multicall binary. |
| **Tests** | `scripts/qemu-test.sh` integration run plus the `init` self-test (`test_*`/`test_sec_*`). |
| **Config system** | Nothing yet. |
| **ISO/initrd/UEFI** | Nothing yet. |
| **Networking** | Nothing yet. |

---

## Known Issues

This document describes the **actual** codebase. For a detailed list of bugs, design
problems, and missing features, see `ISSUES.md`.
