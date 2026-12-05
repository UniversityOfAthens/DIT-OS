# DIT-OS Userland

Freestanding C11 programs for ring 3. There is no host libc and no `libc.a`:
the few libc sources each program needs (`printf`, `malloc`, `errno`, `exit`)
are linked straight into it, and the other helpers (`string.h`, `unistd.h`,
`fcntl.h`, `sys/stat.h`, ...) are static inline wrappers in the headers.

## How it is built

`crt0.asm` provides `_start`, the programs link at the user image base with
`linker.ld`, and `objcopy -O binary` turns them into flat images. The kernel
build runs `make -C userland` itself.

- `init.bin` is embedded in the kernel and copied to the user window; it
  carries init (PID 1) and the shell.
- `greeter.elf` is seeded into ramfs for the execve self-test.
- `utils.elf` is the multicall utility binary, seeded as `/utils` so the
  shell can `execve` it. `argv[0]` selects the applet, so the shell maps a
  bare `wc`/`cp`/`mkdir`/... to `/utils` with the same arguments.

Only ELF files in ramfs can be `execve`d, which is why every utility shares
one binary instead of a separate file per command.

## Layout

```
userland/
├── crt0.asm            _start and the signal restorer trampoline
├── linker.ld
├── include/syscall.h   syscall numbers, dit_syscall(), inline wrappers
├── libc/include/       stdio.h, stdlib.h, string.h, unistd.h, fcntl.h,
│                       errno.h, signal.h, time.h, sys/{stat,types,time,shm}.h
├── libc/src/           printf.c, malloc.c, exit.c, errno.c
├── bin/init.c          PID 1: self-test, then the shell
├── bin/greeter.c       demo program for the execve self-test
├── bin/utils.c         multicall applets: cat, cp, echo, false, head, mkdir,
│                       rm, sleep, touch, true, wc
└── shell/main.c        job-control shell; readline.c is the line editor
```

Adding a program means adding it to `PROGRAMS`, its sources to `C_SOURCES`
and an `<name>_OBJECTS` list in `userland/Makefile`. If it has to be
reachable at runtime, embed or seed it in the kernel and add it to
`USERLAND_SOURCES` in `kernel/Makefile`.
