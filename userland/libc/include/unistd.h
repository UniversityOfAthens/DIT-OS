#ifndef USERLAND_LIBC_UNISTD_H
#define USERLAND_LIBC_UNISTD_H

/* DIT-OS libc - POSIX names for the process and file syscalls.
 *
 * The wrappers themselves live in syscall.h so the shell and init can use
 * them without pulling in this header. They return the raw negative errno
 * and set errno, not the -1 POSIX form. */

#include <syscall.h>
#include <sys/types.h>

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#endif
