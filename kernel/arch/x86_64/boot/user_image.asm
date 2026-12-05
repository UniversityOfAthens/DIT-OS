; =============================================================================
; DIT-OS Kernel - User programs embedded in the kernel image
; The boot image is copied to the user window by init_user_image(); the ELF
; images are seeded into the root filesystem so execve() can load them.
; =============================================================================

BITS 32

section .rodata
global user_image_start
global user_image_end
user_image_start:
    incbin "../userland/build/init.bin"
user_image_end:

; The exec targets have to be real ELFs, not flat binaries like the boot
; image, because execve reads their program headers.
global exec_image_start
global exec_image_end
exec_image_start:
    incbin "../userland/build/greeter.elf"
exec_image_end:

; One multicall binary holds every utility: the shell runs a bare applet name
; by exec'ing this file with the same argv, so argv[0] selects the applet.
global utils_image_start
global utils_image_end
utils_image_start:
    incbin "../userland/build/utils.elf"
utils_image_end:
