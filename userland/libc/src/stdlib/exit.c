// Minimal userland exit() via SYS_exit

#include "stdlib.h"
#include "syscall.h"

void _exit(int code)
{
    // Issue the syscall directly (M19): going through the inline exit()
    // wrapper silently broke if syscall.h's definition changed.
    (void)dit_syscall(SYS_exit, (unsigned int)code, 0, 0, 0, 0);
    __builtin_unreachable();
}
