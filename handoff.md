# Handoff — M47 done; next is M10

**Status: COMPLETE for M47. The M47 change is 83064d6; this handoff commit
sits on top of it. `origin/develop` = 75a4341, so both commits are unpushed.
Not released.**

## Goal
Continue DIT-OS hardening on `develop`. Every step carries its SemVer bump:
patch = fix/hardening, minor = user-visible tier, major = `1.0.0`.

## Done
- **M47 (83064d6)** — `open()` now enforces its access mode:
  - `kernel/syscall/sys_open.cpp`: flags fetched once, must fit 32 bits,
    only `O_RDONLY`/`O_WRONLY`/`O_RDWR` accepted; other bits `-EINVAL`.
  - `kernel/fs/vfs.cpp`: `vfs_open` stores `f->f_flags`; `vfs_read` allows
    `O_RDONLY`/`O_RDWR`, `vfs_write` allows `O_WRONLY`/`O_RDWR`, else
    `-EBADF`.
  - `kernel/syscall/tty.cpp`: console is `O_RDWR`.
  - `kernel/fs/pipe.cpp`: pipe ends are `O_RDONLY` / `O_WRONLY`.
  - `userland/libc/include/fcntl.h` (new): mirrored `O_*` constants.
  - `userland/bin/init.c`: `test_open_flags` — write on `O_RDONLY` is
    `-EBADF`, read on `O_WRONLY` is `-EBADF`, same-byte write succeeds,
    invalid access mode and unimplemented flags are `-EINVAL`.
  - Negative proven: dropping the `vfs_write` check makes the test fail with
    `write on an O_RDONLY fd is -EBADF (got 1)`; restored.
- Docs: CHANGELOG (0.1.2-alpha), ISSUES M47 removed (Top 2 now M10, M7),
  TODO row, filesystem-vfs / c-userland / syscall-abi skills, AGENTS §2.

## Next steps (in order)
1. Push `develop` when asked.
2. **M10** (patch): reject `ata_read_sectors` counts > 255; handle
   0-means-256 explicitly.
3. **M7** (patch): drivers/VMM return specific negative errno values.
4. Releases `0.1.1-alpha` / `0.1.2-alpha` (version strings, dated
   CHANGELOG sections, TODO rows → released, tags, PR to main).
5. Then: shell redirections, M19, preemption, 0.2.0 timers + shm.

## How to verify
```bash
rm -rf kernel/build bootloader/build userland/build
make -C kernel && make -C bootloader all
scripts/qemu-test.sh          # 24/24 PASS, "open flags" marker, 0 FAIL
scripts/cppcheck.sh
pipx run --spec shellcheck-py shellcheck -S style scripts/*.sh
pipx run clang-format==20.1.8 --dry-run -Werror <changed files>
```

## Gotchas
- `_Static_assert` is rejected by the C++17 kernel build; shared headers use
  `DIT_STATIC_ASSERT`.
- Only `abi_layout.cpp` may see userland headers; keep those `-I` paths
  target-scoped in `kernel/Makefile`.
- Files created outside `vfs_open` must set `f_flags` (console `O_RDWR`,
  pipe ends directional) or `vfs_read`/`vfs_write` reject them.
- `read()` may return less than requested (1 KiB per-call max); loop to 0.
- execve accepts only segments inside `0x00400000`–`0x00500000`.
- qemu-test gates: anchored `^` patterns, any `[selftest] FAIL` fails.
- Cooperative scheduling: reap forked helpers; stray SIGCHLD breaks tests.
- Never force-push; commit/push only on request.
