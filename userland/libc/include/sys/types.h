#ifndef USERLAND_LIBC_SYS_TYPES_H
#define USERLAND_LIBC_SYS_TYPES_H

/* DIT-OS libc - basic POSIX types.
 *
 * i386 target: int is 32 bits, so the process and offset types stay 32-bit
 * and match the kernel's int/uint32_t arguments. size_t comes from stddef.h
 * when a translation unit needs it; do not redefine it here. */

typedef int ssize_t;
typedef int pid_t;
typedef int off_t;
typedef unsigned int mode_t;

#endif
