// DIT-OS init: runs the kernel self-test, then the shell.
//
// The self-test covers the process model from user space, so a broken
// page-fault handler, copy-on-write fork or ELF loader shows up at boot
// instead of at the first shell command that happens to need it.

#include "syscall.h"
#include "fcntl.h"
#include "signal.h"
#include "stdio.h"
#include "stdlib.h"
#include "sys/shm.h"
#include "sys/stat.h"
#include "sys/time.h"
#include "time.h"

void userland_shell_main(void);

static int failures;

static void check(int ok, const char* what)
{
    if (ok)
        return;
    printf("[selftest] FAIL: %s\n", what);
    failures++;
}

/* Same, but reports the value so a failing syscall is identifiable. */
static void check_value(int ok, int value, const char* what)
{
    if (ok)
        return;
    printf("[selftest] FAIL: %s (got %d)\n", what, value);
    failures++;
}

/* brk() and mmap() hand out memory lazily, so writing to a fresh page is what
 * exercises the demand-paging path. */
static void test_memory(void)
{
    char* start = (char*)brk(0);
    check(start != 0, "brk(0) returns the break");
    if (!start)
        return;

    char* grown = (char*)brk(start + 0x2000);
    check(grown == start + 0x2000, "brk() grows");

    /* First touch of two new heap pages: both should fault in zeroed. The
     * break is the first address *past* the heap, so stay below it. */
    grown[-1] = 'A';
    grown[-0x2000] = 'B';
    check(grown[-1] == 'A' && grown[-0x2000] == 'B', "brk memory is writable");

    char* block = (char*)mmap(0x1000, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS);
    check(block > (char*)0x1000, "mmap returns a usable address");
    if (block <= (char*)0x1000)
        return;
    for (int i = 0; i < 0x1000; i++)
        block[i] = (char)(i & 0xFF);
    int sum = 0;
    for (int i = 0; i < 0x1000; i++)
        sum += (unsigned char)block[i];
    /* 0x1000 bytes hold 16 repeats of the pattern 0..255. */
    check_value(sum == 16 * (255 * 256) / 2, sum,
                "mmap memory reads back what was written");
    check(munmap(block, 0x1000) == 0, "munmap succeeds");

    /* Shrinking the break keeps the page that straddles the new value. */
    char* back = (char*)brk(start);
    check(back == start, "brk() shrinks back");
}

/* munmap() reports a bad range with -EINVAL; a bare -1 would reach ring 3 as
 * -EPERM and hide the real error. */
static void test_munmap_errno(void)
{
    int before = failures;
    int r = munmap(0, 0);
    check_value(r == -EINVAL, r, "munmap rejects a zero length");
    r = munmap((void*)0x00300000, 0x1000);
    check_value(r == -EINVAL, r, "munmap rejects an address below the window");
    r = munmap((void*)0x00C00001, 0x1000);
    check_value(r == -EINVAL, r, "munmap rejects an unaligned address");
    r = munmap((void*)0x00C00000, 0xFFFFFFFFu);
    check_value(r == -EINVAL, r, "munmap rejects a length past the window");

    void* page =
        mmap(0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS);
    check((int)page > 0, "mmap a page to unmap");
    if ((int)page > 0)
    {
        r = munmap(page, 0x1000);
        check_value(r == 0, r, "munmap releases the mapping");
        r = munmap(page, 0x1000);
        check_value(r == 0, r, "munmap of an unmapped range is 0");
    }

    if (failures == before)
        printf("[selftest] munmap: invalid ranges are -EINVAL\n");
}

/* The child changes a value the parent wrote before the fork; the parent must
 * not see it, which is what copy-on-write guarantees. */
static void test_fork(void)
{
    volatile char marker = 0x12;
    char* address = (char*)&marker;

    int pid = fork();
    check_value(pid >= 0, pid, "fork succeeds");
    if (pid == 0)
    {
        marker = 0x34;
        write(1, "[selftest] child ran\n", 22);
        exit(7);
    }
    if (pid < 0)
        return;

    check(marker == 0x12, "parent memory survives the child");
    check(*address == 0x12, "parent copy of the shared page is intact");

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid returns the child pid");
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(exit_code == 7, exit_code, "waitpid returns the exit code");

    int none = waitpid(-1, 0, 0);
    check_value(none == -ECHILD, none, "waitpid without children is -ECHILD");
}

/* execve replaces the child with another program from the filesystem. */
static void test_execve(void)
{
    char* argv[] = { (char*)"greeter", 0 };
    char* envp[] = { 0 };

    int pid = fork();
    check_value(pid >= 0, pid, "fork for execve succeeds");
    if (pid == 0)
    {
        /* Only reached when execve failed. */
        printf("[selftest] execve returned %d\n",
               execve("/greeter", argv, envp));
        exit(1);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after execve");
    int exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(exit_code == 3, exit_code,
                "the exec'd program ran and exited with 3");
}

/* stat() and fstat() read file metadata back from ramfs. The size is printed
 * rather than compared: scripts/qemu-test.sh derives it from the seeded text,
 * so the test does not duplicate the number. */
static void test_stat(void)
{
    struct stat by_path = { 0 };
    int r = stat("/hello.txt", &by_path);
    check_value(r == 0, r, "stat /hello.txt succeeds");
    const int have_path = (r == 0);
    if (have_path)
    {
        check(S_ISREG(by_path.st_mode), "/hello.txt is a regular file");
        printf("[selftest] stat: /hello.txt %d bytes\n", (int)by_path.st_size);
    }

    struct stat root = { 0 };
    r = stat("/", &root);
    check_value(r == 0, r, "stat of the root directory succeeds");
    if (r == 0)
        check(S_ISDIR(root.st_mode), "/ is a directory");

    struct stat missing = { 0 };
    r = stat("/no-such-file", &missing);
    check_value(r == -ENOENT, r, "stat of a missing file is -ENOENT");

    int fd = open("/hello.txt", 0);
    check_value(fd >= 0, fd, "open /hello.txt for fstat");
    if (fd < 0)
        return;

    struct stat by_fd = { 0 };
    r = fstat(fd, &by_fd);
    check_value(r == 0, r, "fstat succeeds");
    /* Comparing against by_path is only meaningful if that call succeeded. */
    if (r == 0 && have_path)
        check(by_fd.st_size == by_path.st_size &&
                  by_fd.st_ino == by_path.st_ino,
              "fstat matches stat");

    r = close(fd);
    check_value(r == 0, r, "close after fstat succeeds");

    /* The slot must be gone from the table, not just the file released. */
    r = fstat(fd, &by_fd);
    check_value(r == -EBADF, r, "fstat of a closed fd is -EBADF");
}

/* The multicall utility binary must be in ramfs: the shell falls back to it
 * for every applet name, and seed_file() silently drops an oversized image. */
static void test_utils_image(void)
{
    struct stat st = { 0 };
    int r = stat("/utils", &st);
    check_value(r == 0, r, "the utility binary is seeded");
    if (r != 0)
        return;
    check(S_ISREG(st.st_mode), "/utils is a regular file");
    check(st.st_size > 0 && st.st_size <= 64 * 1024,
          "the utility image fits the ramfs file cap");

    int fd = open("/utils", O_RDONLY);
    check_value(fd >= 0, fd, "open /utils");
    if (fd < 0)
        return;
    unsigned char magic[4] = { 0 };
    int n = read(fd, magic, sizeof(magic));
    check_value(n == 4, n, "read the /utils ELF header");
    check(magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' &&
              magic[3] == 'F',
          "/utils is an ELF image");
    close(fd);
}

/* Default actions: SIGKILL/SIGTERM terminate and ignored signals do
 * nothing. init (PID 1) cannot be stopped or killed. */
static void test_kill(void)
{
    int self = getpid();

    int r = kill(self, 0);
    check_value(r == 0, r, "kill(self, 0) succeeds");

    r = kill(self, SIGCHLD);
    check_value(r == 0, r, "SIGCHLD is ignored by default");

    r = kill(self, SIGSTOP);
    check_value(r == 0, r, "SIGSTOP to init is accepted and discarded");

    /* Self-delivery happens at syscall exit, so this must run in a child. */
    int pid = fork();
    check_value(pid >= 0, pid, "fork for SIGKILL succeeds");
    if (pid == 0)
    {
        kill(getpid(), SIGKILL);
        /* Reached only if delivery failed. */
        exit(1);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after SIGKILL");
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
          "SIGKILL terminates the child");
    printf("[selftest] kill: SIGKILL status %d\n", status);

    /* A blocked task must be woken so the pending signal is delivered. */
    pid = fork();
    check_value(pid >= 0, pid, "fork for blocked SIGTERM succeeds");
    if (pid == 0)
    {
        char c;
        read(0, &c, 1); /* blocks until the parent signals us */
        exit(1);
    }
    if (pid < 0)
        return;

    r = kill(pid, SIGTERM);
    check_value(r == 0, r, "parent can signal its child");
    status = -1;
    reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after SIGTERM");
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM,
          "SIGTERM terminates a blocked child");
}

/* A user fault is reported through the wait status as SIGSEGV. */
static void test_fault_signal(void)
{
    int pid = fork();
    check_value(pid >= 0, pid, "fork for fault status succeeds");
    if (pid == 0)
    {
        /* Deliberate fault: it is the only way to test that a user page fault
         * is reported to the parent as SIGSEGV. */
        // cppcheck-suppress nullPointer
        *(volatile int*)0 = 1;
        exit(1);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after user fault");
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV,
          "a user fault is reported as SIGSEGV");
}

/* copy_to_user() must break fork()'s COW instead of failing (M39): a global
 * struct filled before fork() is present but read-only in the child, so a
 * syscall writing it exercises the COW path. The parent's copy must stay
 * untouched, proving the child got a private page. */
static struct stat g_cow_stat;

static void test_cow_copy_to_user(void)
{
    for (unsigned int i = 0; i < sizeof(g_cow_stat); i++)
        ((unsigned char*)&g_cow_stat)[i] = 0xAA;

    int pid = fork();
    check_value(pid >= 0, pid, "fork for COW copy_to_user succeeds");
    if (pid == 0)
    {
        int fd = open("/hello.txt", 0);
        if (fd < 0)
            exit(2);
        /* Before the fix this returned -EFAULT: the COW page is not yet
         * writable, so the write=true range check rejected it. */
        int r = fstat(fd, &g_cow_stat);
        if (r != 0)
            exit(3);
        struct stat by_fd = { 0 };
        r = fstat(fd, &by_fd);
        close(fd);
        if (r != 0)
            exit(4);
        if (g_cow_stat.st_mode != by_fd.st_mode ||
            g_cow_stat.st_size != by_fd.st_size ||
            g_cow_stat.st_ino != by_fd.st_ino)
            exit(5);
        exit(0);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after COW copy_to_user");
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 0, code, "fstat into a COW page succeeds (M39)");

    int untouched = 1;
    for (unsigned int i = 0; i < sizeof(g_cow_stat); i++)
    {
        if (((const unsigned char*)&g_cow_stat)[i] != 0xAA)
        {
            untouched = 0;
            break;
        }
    }
    check(untouched, "fork() isolates the child's COW copy");
}

/* fork() must take a reference for every page it shares, including a code
 * image page this process already made private: vmm_clone_user_directory()
 * pre-maps the image in the new space and skipped frame_ref() whenever the
 * destination PTE was present. The child then owned the only reference, so
 * its exit freed a frame the parent still mapped (M42). A neighbouring
 * global on the same page detects a COW break that zeroes the page. */
static volatile unsigned int g_cow_probe;
static volatile unsigned int g_cow_guard;

static void test_cow_frame_refcount(void)
{
    g_cow_guard = 0xC0FFEE00u;
    g_cow_probe = 0x11111111u;

    int pid = fork();
    check_value(pid >= 0, pid, "fork for COW frame refcount succeeds");
    if (pid == 0)
    {
        g_cow_probe = 0x33333333u;
        exit(0);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after COW frame refcount");

    g_cow_probe = 0x44444444u;
    check_value(g_cow_probe == 0x44444444u, (int)g_cow_probe,
                "parent still writes its COW page after the child exits");
    check_value(g_cow_guard == 0xC0FFEE00u, (int)g_cow_guard,
                "COW break preserves the rest of the page (M42)");
}

/* A dead parent's children are reparented to PID 1 (init), so their zombies
 * stay reapable instead of leaking forever (M40). */
static void test_orphan_reparent(void)
{
    int parent = fork();
    check_value(parent >= 0, parent, "fork for orphan reparenting succeeds");
    if (parent == 0)
    {
        int child = fork();
        if (child == 0)
            exit(5);
        if (child < 0)
            exit(2);
        exit(0);
    }
    if (parent < 0)
        return;

    int status = -1;
    int reaped = waitpid(parent, &status, 0);
    check_value(reaped == parent, reaped,
                "waitpid reaps the exiting middle parent");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    {
        check(0, "the middle parent exits normally");
        return;
    }

    /* The grandchild is now init's child and must be reapable. */
    reaped = waitpid(-1, &status, 0);
    check_value(reaped > 0, reaped, "init reaps a reparented orphan");
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 5, code, "the reparented orphan keeps its exit code");
}

/* Security probes: every pointer and descriptor below is untrusted, so the
 * kernel must return an error instead of dereferencing it. None of these is
 * expected to fault, so they run in init itself rather than a child. */
static void test_sec_stat_bad_pointers(void)
{
    struct stat st = { 0 };

    /* Kernel memory (the start of the kernel image) as the path. */
    int r = stat((const char*)0x00100000, &st);
    check_value(r == -EFAULT, r,
                "security: stat path in kernel memory is -EFAULT");

    /* Kernel memory as the result buffer. */
    r = stat("/hello.txt", (struct stat*)0x00100000);
    check_value(r == -EFAULT, r,
                "security: stat result in kernel memory is -EFAULT");

    r = stat(0, &st);
    check_value(r == -EFAULT, r, "security: stat NULL path is -EFAULT");

    r = stat("/hello.txt", 0);
    check_value(r == -EFAULT, r, "security: stat NULL result is -EFAULT");

    /* addr + sizeof(struct stat) wraps past the end of the address space. */
    r = stat("/hello.txt", (struct stat*)0xFFFFFFF0u);
    check_value(r == -EFAULT, r, "security: stat wrapping result is -EFAULT");
}

static void test_sec_fstat_bad_fd(void)
{
    /* Mirrors FD_TABLE_SIZE in kernel/include/syscall/fd.hpp. */
    enum
    {
        TEST_FD_TABLE_SIZE = 32
    };
    struct stat st = { 0 };

    int r = fstat(-1, &st);
    check_value(r == -EBADF, r, "security: fstat(-1) is -EBADF");

    /* fd 0 is the console: a character device with no inode. */
    r = fstat(0, &st);
    check_value(r == 0 && S_ISCHR(st.st_mode), r, "fstat(0) is the console");

    r = fstat(TEST_FD_TABLE_SIZE, &st);
    check_value(r == -EBADF, r, "security: fstat past the table is -EBADF");
}

/* The result struct is copied to user space, so the kernel must write every
 * byte of it: a field (or padding) left at the caller's fill pattern would
 * leak kernel stack contents (CVE-2018-11508 class). */
static void test_sec_stat_uninitialised(void)
{
    struct stat st;
    for (unsigned i = 0; i < sizeof(st); i++)
        ((unsigned char*)&st)[i] = 0xAA;

    int r = stat("/hello.txt", &st);
    check_value(r == 0, r, "security: stat into a 0xAA-filled struct");
    if (r != 0)
        return;

    check(st.st_dev == 0 && st.st_rdev == 0 && st.st_blksize == 0,
          "security: stat zero-fills fields it does not report");

    int leftover = 0;
    for (unsigned i = 0; i < sizeof(st); i++)
    {
        if (((const unsigned char*)&st)[i] == 0xAA)
            leftover++;
    }
    check_value(leftover == 0, leftover,
                "security: stat writes every byte of struct stat");
}

/* Broadcast (-1) is not supported and signal numbers are bounds-checked
 * before use. pid 0 is the caller's group; signal 0 only probes it. */
static void test_sec_kill_invalid(void)
{
    int self = getpid();

    int r = kill(0, 0);
    check_value(r == 0, r, "kill(0, 0) probes the caller's group");
    r = kill(-1, SIGKILL);
    check_value(r == -EINVAL, r, "security: kill(-1) is -EINVAL");
    r = kill(self, -1);
    check_value(r == -EINVAL, r, "security: kill with signal -1 is -EINVAL");
    r = kill(self, NSIG);
    check_value(r == -EINVAL, r, "security: kill with signal NSIG is -EINVAL");

    /* A pid far above any allocated one must not be confused with a task. */
    r = kill(999999, 0);
    check_value(r == -ESRCH, r, "security: kill of a missing pid is -ESRCH");
    r = kill(-999999, 0);
    check_value(r == -ESRCH, r, "security: kill of a missing group is -ESRCH");
    /* -INT_MIN overflows; it must not alias any group. */
    r = kill((int)0x80000000u, 0);
    check_value(r == -EINVAL, r, "security: kill(INT_MIN) is -EINVAL");
}

/* Only self and direct children may be signalled: a child must not be able
 * to kill init (PID 1). Signal 0 checks the permission without delivering a
 * fatal signal, so a regression fails the assertion instead of taking the
 * self-test down with it. */
static void test_sec_kill_parent(void)
{
    int pid = fork();
    check_value(pid >= 0, pid, "fork for kill permission probe succeeds");
    if (pid == 0)
    {
        int r = kill(1, 0);
        exit(r == -EPERM ? 0 : 1);
    }
    if (pid < 0)
        return;

    int status = -1;
    int reaped = waitpid(pid, &status, 0);
    check_value(reaped == pid, reaped, "waitpid after kill permission probe");
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 0, code, "security: a child cannot kill its parent");
}

/* ---- Signals ---------------------------------------------------------- */

static volatile int g_sig_count;
static volatile int g_sig_last;

static void count_signal(int sig)
{
    g_sig_count++;
    g_sig_last = sig;
}

static int install(int sig, sighandler_t handler, unsigned int flags)
{
    struct sigaction act;
    act.sa_handler = handler;
    act.sa_mask = 0;
    act.sa_flags = flags;
    act.sa_restorer = 0;
    return sigaction(sig, &act, 0);
}

/* Wait for @pid and return its wait status (-1 if waitpid failed). */
static int wait_status(int pid, int options)
{
    int status = -1;
    int reaped = waitpid(pid, &status, options);
    return reaped == pid ? status : -1;
}

/* A caught signal runs its handler on the way out of the raising syscall
 * and returns to the interrupted code through sigreturn. */
static void test_signal_handler(void)
{
    g_sig_count = 0;
    int r = install(SIGUSR1, count_signal, 0);
    check_value(r == 0, r, "sigaction installs a handler");

    struct sigaction old;
    r = sigaction(SIGUSR1, 0, &old);
    check_value(r == 0, r, "sigaction queries the current action");
    check(old.sa_handler == count_signal, "sigaction reports the handler");

    /* Live values across the handler prove sigreturn restored the
     * registers, not just EIP. */
    volatile int before = 1234;
    r = raise(SIGUSR1);
    check_value(r == 0, r, "raise(SIGUSR1) succeeds");
    check_value(g_sig_count == 1, g_sig_count, "the handler ran once");
    check_value(g_sig_last == SIGUSR1, g_sig_last,
                "the handler received the signal number");
    check(before == 1234, "context survives the handler");
    printf("[selftest] signal: handler ran for %d\n", g_sig_last);

    r = install(SIGUSR1, SIG_DFL, 0);
    check_value(r == 0, r, "sigaction restores SIG_DFL");
}

/* A blocked signal stays pending and is delivered once unblocked. */
static void test_signal_mask(void)
{
    g_sig_count = 0;
    install(SIGUSR2, count_signal, 0);

    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIGUSR2);
    sigset_t old;
    int r = sigprocmask(SIG_BLOCK, &block, &old);
    check_value(r == 0, r, "sigprocmask blocks SIGUSR2");

    raise(SIGUSR2);
    check_value(g_sig_count == 0, g_sig_count, "a blocked signal waits");

    sigset_t pending = 0;
    r = sigpending(&pending);
    check_value(r == 0, r, "sigpending succeeds");
    check(sigismember(&pending, SIGUSR2) == 1, "sigpending reports SIGUSR2");

    /* SIGKILL and SIGSTOP cannot be blocked: they are dropped silently. */
    sigset_t all;
    sigfillset(&all);
    sigset_t during = 0;
    sigprocmask(SIG_BLOCK, &all, &during);
    sigset_t now = 0;
    sigprocmask(SIG_BLOCK, 0, &now);
    check(!sigismember(&now, SIGKILL) && !sigismember(&now, SIGSTOP),
          "SIGKILL and SIGSTOP cannot be blocked");
    sigprocmask(SIG_SETMASK, &during, 0);

    r = sigprocmask(SIG_SETMASK, &old, 0);
    check_value(r == 0, r, "sigprocmask unblocks");
    check_value(g_sig_count == 1, g_sig_count,
                "unblocking delivers the pending signal");
    install(SIGUSR2, SIG_DFL, 0);
}

/* sigsuspend() swaps the mask, sleeps until a handler runs, and puts the
 * old mask back afterwards. */
static void test_sigsuspend(void)
{
    g_sig_count = 0;
    install(SIGUSR1, count_signal, 0);
    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIGUSR1);
    sigset_t old;
    sigprocmask(SIG_BLOCK, &block, &old);
    raise(SIGUSR1);

    sigset_t wait_mask;
    sigemptyset(&wait_mask);
    int r = sigsuspend(&wait_mask);
    check_value(r == -EINTR, r, "sigsuspend returns -EINTR");
    check_value(g_sig_count == 1, g_sig_count, "sigsuspend ran the handler");

    sigset_t now = 0;
    sigprocmask(SIG_BLOCK, 0, &now);
    check(sigismember(&now, SIGUSR1) == 1, "sigsuspend restores the mask");
    sigprocmask(SIG_SETMASK, &old, 0);
    install(SIGUSR1, SIG_DFL, 0);
}

/* The parent learns that the child is about to block: the child writes a
 * byte, then (no preemption) keeps the CPU until it blocks itself. */
static void sync_wait(int fd)
{
    char c;
    (void)read(fd, &c, 1);
}

/* A caught signal interrupts a blocking read with -EINTR. */
static void test_signal_eintr(void)
{
    int sync[2];
    int r = pipe(sync);
    check_value(r == 0, r, "pipe for EINTR sync");
    if (r != 0)
        return;
    install(SIGUSR1, count_signal, 0);
    int pid = fork();
    if (pid == 0)
    {
        close(sync[0]);
        g_sig_count = 0;
        write(sync[1], "r", 1);
        char c;
        r = read(0, &c, 1);
        exit(r == -EINTR && g_sig_count == 1 ? 0 : 1);
    }
    install(SIGUSR1, SIG_DFL, 0);
    close(sync[1]);
    if (pid < 0)
    {
        close(sync[0]);
        return;
    }
    sync_wait(sync[0]);
    kill(pid, SIGUSR1);
    int status = wait_status(pid, 0);
    close(sync[0]);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 0, code, "a handler interrupts read() with -EINTR");
}

static int g_restart_fd = -1;

static void restart_handler(int sig)
{
    g_sig_count++;
    g_sig_last = sig;
    write(g_restart_fd, "h", 1);
}

/* With SA_RESTART the interrupted read() runs again after the handler and
 * returns the data that arrives later. */
static void test_sa_restart(void)
{
    int sync[2];
    int data[2];
    if (pipe(sync) != 0 || pipe(data) != 0)
    {
        check(0, "pipes for SA_RESTART");
        return;
    }
    int pid = fork();
    if (pid == 0)
    {
        close(sync[0]);
        close(data[1]);
        g_restart_fd = sync[1];
        g_sig_count = 0;
        install(SIGUSR1, restart_handler, SA_RESTART);
        write(sync[1], "r", 1);
        char c = 0;
        int r = read(data[0], &c, 1);
        exit(r == 1 && c == 'x' && g_sig_count == 1 ? 0 : 1);
    }
    close(sync[1]);
    close(data[0]);
    if (pid < 0)
        return;
    sync_wait(sync[0]); /* child is in read() */
    kill(pid, SIGUSR1);
    sync_wait(sync[0]); /* handler ran; read() restarted and blocked */
    write(data[1], "x", 1);
    int status = wait_status(pid, 0);
    close(sync[0]);
    close(data[1]);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 0, code, "SA_RESTART restarts an interrupted read");
}

/* SIGCHLD reaches the parent when a child exits. */
static void test_sigchld(void)
{
    g_sig_count = 0;
    install(SIGCHLD, count_signal, 0);
    int pid = fork();
    if (pid == 0)
        exit(0);
    int status = wait_status(pid, 0);
    check(WIFEXITED(status), "SIGCHLD child exits");
    check_value(g_sig_count == 1 && g_sig_last == SIGCHLD, g_sig_count,
                "the parent gets SIGCHLD");
    install(SIGCHLD, SIG_DFL, 0);
}

/* A parent that ignores SIGCHLD (or sets SA_NOCLDWAIT) must not accumulate
 * zombies: POSIX (XSI) has the kernel reap such children itself, so a later
 * waitpid reports -ECHILD instead of the child's status (L23). The child
 * runs and exits while the parent is blocked on the sync pipe, and the
 * deferred reaper frees it at the next syscall exit. */
static void test_sigchld_autoreap(void)
{
    int sync[2];
    if (pipe(sync) != 0)
    {
        check(0, "pipe for SIGCHLD auto-reap");
        return;
    }

    install(SIGCHLD, SIG_IGN, 0);
    int pid = fork();
    check_value(pid >= 0, pid, "fork for ignored SIGCHLD");
    if (pid == 0)
    {
        close(sync[0]);
        char c = 'r';
        (void)write(sync[1], &c, 1);
        exit(0);
    }
    if (pid > 0)
    {
        sync_wait(sync[0]);
        getpid(); /* the deferred reaper runs on syscall exit */
        int status = 0;
        int r = waitpid(pid, &status, 0);
        check_value(r == -ECHILD, r, "an ignored SIGCHLD child is auto-reaped");
    }

    /* SA_NOCLDWAIT is accepted and reaps the same way. */
    struct sigaction act;
    act.sa_handler = SIG_DFL;
    act.sa_mask = 0;
    act.sa_flags = SA_NOCLDWAIT;
    act.sa_restorer = 0;
    int r = sigaction(SIGCHLD, &act, 0);
    check_value(r == 0, r, "sigaction accepts SA_NOCLDWAIT");
    pid = fork();
    check_value(pid >= 0, pid, "fork for SA_NOCLDWAIT");
    if (pid == 0)
    {
        close(sync[0]);
        char c = 'r';
        (void)write(sync[1], &c, 1);
        exit(0);
    }
    if (pid > 0)
    {
        sync_wait(sync[0]);
        getpid();
        int status = 0;
        int w = waitpid(pid, &status, 0);
        check_value(w == -ECHILD, w, "an SA_NOCLDWAIT child is auto-reaped");
    }

    /* Ten rounds of fork/exit under an ignoring parent, then fork again:
     * auto-reaping must keep task bookkeeping from piling up. */
    for (int i = 0; i < 10; i++)
    {
        int cpid = fork();
        if (cpid == 0)
        {
            close(sync[0]);
            char c = 'r';
            (void)write(sync[1], &c, 1);
            exit(0);
        }
        check_value(cpid >= 0, cpid, "fork round under ignored SIGCHLD");
        if (cpid < 0)
            break;
        sync_wait(sync[0]);
    }
    int probe = fork();
    check_value(probe >= 0, probe, "fork still works after auto-reaps");
    if (probe == 0)
    {
        close(sync[0]);
        char c = 'r';
        (void)write(sync[1], &c, 1);
        exit(0);
    }
    if (probe > 0)
        sync_wait(sync[0]);
    close(sync[0]);
    close(sync[1]);
    install(SIGCHLD, SIG_DFL, 0);
    printf("[selftest] sigchld: auto-reap ok\n");
}

static void exit_42(int sig)
{
    (void)sig;
    exit(42);
}

/* Faults raise real signals: a handler can catch SIGSEGV, and other
 * exceptions report their own signal. */
static void test_fault_signals(void)
{
    int pid = fork();
    if (pid == 0)
    {
        install(SIGSEGV, exit_42, 0);
        /* Deliberate fault: the handler must run instead of the default
         * termination. */
        // cppcheck-suppress nullPointer
        *(volatile int*)0 = 1;
        exit(1);
    }
    int status = wait_status(pid, 0);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 42, code, "a SIGSEGV handler catches a fault");

    pid = fork();
    if (pid == 0)
    {
        __asm__ volatile("ud2");
        exit(1);
    }
    status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGILL, status,
                "an invalid opcode is SIGILL");

    pid = fork();
    if (pid == 0)
    {
        /* An ignored fault signal cannot stop the fault from killing. */
        install(SIGFPE, SIG_IGN, 0);
        /* A real div instruction: the compiler turns 1 / x into a compare. */
        unsigned int quotient = 1;
        __asm__ volatile("xor %%edx, %%edx\n\t"
                         "div %1"
                         : "+a"(quotient)
                         : "r"(0u)
                         : "edx");
        exit((int)quotient);
    }
    status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGFPE, status,
                "a divide error is SIGFPE even when ignored");
}

/* A spinning task still takes timer IRQs, so a signal is delivered at the
 * next IRQ return even though the task never enters a syscall. */
static void test_signal_spinning_child(void)
{
    int pid = fork();
    if (pid == 0)
    {
        for (;;)
        {
        }
    }
    if (pid < 0)
        return;
    kill(pid, SIGTERM);
    int status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM, status,
                "a signal reaches a task spinning in user mode");
}

/* ---- Time and shared memory ------------------------------------------ */

static void test_nanosleep(void)
{
    struct timespec zero = { 0, 0 };
    int r = nanosleep(&zero, 0);
    check_value(r == 0, r, "nanosleep(0) returns immediately");

    /* Arm a one-shot SIGALRM, then sleep for a second: the signal must cut
     * the sleep short and report the time left. */
    g_sig_count = 0;
    r = install(SIGALRM, count_signal, 0);
    check_value(r == 0, r, "install the SIGALRM handler");

    struct itimerval timer;
    timer.it_interval.tv_sec = 0;
    timer.it_interval.tv_usec = 0;
    timer.it_value.tv_sec = 0;
    timer.it_value.tv_usec = 20000;
    r = setitimer(ITIMER_REAL, &timer, 0);
    check_value(r == 0, r, "setitimer arms ITIMER_REAL");

    struct timespec req = { 1, 0 };
    struct timespec rem = { -1, -1 };
    r = nanosleep(&req, &rem);
    check_value(r == -EINTR, r, "SIGALRM interrupts nanosleep");
    check_value(g_sig_count > 0, g_sig_count, "the SIGALRM handler ran");
    check_value(g_sig_last == SIGALRM, g_sig_last, "SIGALRM is delivered");
    check(rem.tv_sec == 0 && rem.tv_nsec > 0,
          "nanosleep reports the time left after EINTR");

    struct itimerval left;
    r = getitimer(ITIMER_REAL, &left);
    check_value(r == 0, r, "getitimer after a one-shot expiry");
    check(left.it_value.tv_sec == 0 && left.it_value.tv_usec == 0,
          "a one-shot itimer is disarmed after firing");
    check(left.it_interval.tv_sec == 0 && left.it_interval.tv_usec == 0,
          "a one-shot itimer has no reload value");
    (void)install(SIGALRM, SIG_DFL, 0);
}

static void test_setitimer(void)
{
    g_sig_count = 0;
    int r = install(SIGALRM, count_signal, 0);
    check_value(r == 0, r, "install the SIGALRM handler");

    struct itimerval timer;
    timer.it_interval.tv_sec = 0;
    timer.it_interval.tv_usec = 20000;
    timer.it_value.tv_sec = 0;
    timer.it_value.tv_usec = 20000;
    r = setitimer(ITIMER_REAL, &timer, 0);
    check_value(r == 0, r, "setitimer arms a repeating timer");

    struct itimerval old;
    r = getitimer(ITIMER_REAL, &old);
    check_value(r == 0, r, "getitimer reports the armed timer");
    check(old.it_value.tv_usec > 0, "getitimer reports time until expiry");
    check_value(old.it_interval.tv_usec == 20000, old.it_interval.tv_usec,
                "getitimer reports the reload value");

    /* Spin in user mode: only timer IRQs returning to ring 3 can run the
     * handler, which is exactly what this checks. */
    for (volatile unsigned int i = 0; i < 500000000u && g_sig_count < 2; i++)
    {
    }
    check_value(g_sig_count >= 2, g_sig_count,
                "a repeating itimer fires repeatedly");

    struct itimerval disarm;
    disarm.it_interval.tv_sec = 0;
    disarm.it_interval.tv_usec = 0;
    disarm.it_value.tv_sec = 0;
    disarm.it_value.tv_usec = 0;
    r = setitimer(ITIMER_REAL, &disarm, &old);
    check_value(r == 0, r, "setitimer disarms the timer");
    check(old.it_value.tv_usec > 0, "disarming returns the old value");
    r = getitimer(ITIMER_REAL, &old);
    check_value(r == 0, r, "getitimer after disarm");
    check(old.it_value.tv_sec == 0 && old.it_value.tv_usec == 0,
          "a disarmed timer reports no value");
    check(old.it_interval.tv_sec == 0 && old.it_interval.tv_usec == 0,
          "a disarmed timer reports no interval");
    (void)install(SIGALRM, SIG_DFL, 0);
}

static void test_sec_time(void)
{
    int r = nanosleep((const struct timespec*)0x1000, 0);
    check_value(r == -EFAULT, r, "security: nanosleep rejects a bad pointer");

    struct timespec bad = { 0, 1000000000 };
    r = nanosleep(&bad, 0);
    check_value(r == -EINVAL, r, "security: nanosleep rejects tv_nsec >= 1e9");
    bad.tv_sec = -1;
    bad.tv_nsec = 0;
    r = nanosleep(&bad, 0);
    check_value(r == -EINVAL, r, "security: nanosleep rejects a negative time");

    struct itimerval it;
    it.it_interval.tv_sec = 0;
    it.it_interval.tv_usec = 0;
    it.it_value.tv_sec = 0;
    it.it_value.tv_usec = 0;
    r = setitimer(2, &it, 0);
    check_value(r == -EINVAL, r,
                "security: setitimer rejects an unknown timer");
    r = setitimer(ITIMER_REAL, (const struct itimerval*)0x1000, 0);
    check_value(r == -EFAULT, r, "security: setitimer rejects a bad pointer");
    it.it_value.tv_usec = 1000000;
    r = setitimer(ITIMER_REAL, &it, 0);
    check_value(r == -EINVAL, r, "security: setitimer rejects tv_usec >= 1e6");
    r = getitimer(ITIMER_REAL, (struct itimerval*)0x1000);
    check_value(r == -EFAULT, r, "security: getitimer rejects a bad pointer");
}

static void test_shm(void)
{
    int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
    check_value(id >= 0, id, "shmget creates a private segment");
    if (id < 0)
        return;

    int* p = (int*)shmat(id, 0, 0);
    check_value((int)p > 0, (int)p, "shmat returns a user address");
    if ((int)p <= 0)
    {
        (void)shmctl(id, IPC_RMID, 0);
        return;
    }
    p[0] = 0x12345678;
    p[1] = 0;

    int pid = fork();
    if (pid == 0)
    {
        p[1] = 0x0abcdef;
        exit(0);
    }
    check_value(pid >= 0, pid, "fork with a shared mapping");
    if (pid > 0)
    {
        int status = wait_status(pid, 0);
        check_value(WIFEXITED(status) && WEXITSTATUS(status) == 0, status,
                    "the shared-memory child exits");
    }
    check_value(p[1] == 0x0abcdef, p[1],
                "a shared page is visible across fork");

    check_value(shmdt(p) == 0, -1, "shmdt detaches the segment");
    int* q = (int*)shmat(id, 0, 0);
    check_value((int)q > 0, (int)q, "shmat re-attaches the segment");
    if ((int)q > 0)
    {
        check_value(q[0] == 0x12345678, q[0],
                    "shared memory survives a detach");
        check_value(q[1] == 0x0abcdef, q[1], "shared memory keeps fork writes");
        check_value(shmctl(id, IPC_RMID, 0) == 0, -1,
                    "shmctl(IPC_RMID) removes the segment");
        q[0] = 7;
        check_value(q[0] == 7, q[0],
                    "a removed segment stays usable while attached");
        check_value(shmdt(q) == 0, -1, "detach the removed segment");
        void* gone = shmat(id, 0, 0);
        check_value((int)gone == -EINVAL, (int)gone,
                    "a removed segment cannot be re-attached");
    }

    /* Keyed lookup and IPC_EXCL. */
    int key = 0x5151;
    int a = shmget(key, 4096, IPC_CREAT | 0600);
    check_value(a >= 0, a, "shmget creates a keyed segment");
    if (a < 0)
        return;
    int b = shmget(key, 4096, 0600);
    check_value(b == a, b, "shmget finds an existing key");
    int c = shmget(key, 4096, IPC_CREAT | IPC_EXCL | 0600);
    check_value(c == -EEXIST, c, "IPC_EXCL rejects an existing key");
    int big = shmget(key, 8192, 0600);
    check_value(big == -EINVAL, big,
                "an existing key rejects a larger request");
    check_value(shmctl(a, IPC_RMID, 0) == 0, -1, "remove the keyed segment");
    int gone_key = shmget(key, 4096, 0600);
    check_value(gone_key == -ENOENT, gone_key,
                "a removed key is no longer found");
}

static void test_sec_shm(void)
{
    int r = shmget(IPC_PRIVATE, 0, IPC_CREAT);
    check_value(r == -EINVAL, r, "security: shmget rejects a zero size");
    r = shmget(IPC_PRIVATE, 0xfffff000u, IPC_CREAT);
    check_value(r == -EINVAL, r, "security: shmget rejects a wrapping size");
    r = shmget(IPC_PRIVATE, 256 * 1024 + 1, IPC_CREAT);
    check_value(r == -EINVAL, r, "security: shmget caps the segment size");
    r = shmget(IPC_PRIVATE, 4096, 0x80000000u);
    check_value(r == -EINVAL, r, "security: shmget rejects unknown flags");

    int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
    check_value(id >= 0, id, "security: shmget creates a probe segment");
    if (id < 0)
        return;

    void* p = shmat(id, (void*)0x00400000, 0);
    check_value((int)p == -EINVAL, (int)p,
                "security: shmat rejects a requested address");
    p = shmat(id, 0, 0x80000000u);
    check_value((int)p == -EINVAL, (int)p,
                "security: shmat rejects unknown flags");
    r = shmdt((void*)0x00400000);
    check_value(r == -EINVAL, r,
                "security: shmdt rejects an unattached address");
    r = shmdt((void*)0x00400001);
    check_value(r == -EINVAL, r,
                "security: shmdt rejects an unaligned address");
    r = shmctl(id, 1, 0);
    check_value(r == -EINVAL, r, "security: shmctl rejects an unknown command");
    r = shmctl(-1, IPC_RMID, 0);
    check_value(r == -EINVAL, r, "security: shmctl rejects an invalid id");
    check_value(shmctl(id, IPC_RMID, 0) == 0, -1,
                "security: remove the probe segment");
}

/* Two CPU-bound children share counters with the parent. The parent sleeps
 * while both spin: only timer-driven preemption lets both make progress, and
 * the sleep itself proves that the timer wakes blocked tasks. */
static void test_preemption(void)
{
    int id = shmget(IPC_PRIVATE, 4096, IPC_CREAT | 0600);
    check_value(id >= 0, id, "preemption probe creates a shared segment");
    if (id < 0)
        return;
    volatile int* counters = (volatile int*)shmat(id, 0, 0);
    check_value((int)counters > 0, (int)counters,
                "preemption probe maps its counters");
    if ((int)counters <= 0)
    {
        (void)shmctl(id, IPC_RMID, 0);
        return;
    }
    counters[0] = 0;
    counters[1] = 0;

    int pid1 = fork();
    if (pid1 == 0)
    {
        for (;;)
            counters[0]++;
    }
    check_value(pid1 > 0, pid1, "preemption probe forks the first spinner");
    if (pid1 <= 0)
    {
        (void)shmdt((void*)counters);
        (void)shmctl(id, IPC_RMID, 0);
        return;
    }

    int pid2 = fork();
    if (pid2 == 0)
    {
        for (;;)
            counters[1]++;
    }
    check_value(pid2 > 0, pid2, "preemption probe forks the second spinner");
    if (pid2 <= 0)
    {
        kill(pid1, SIGKILL);
        (void)wait_status(pid1, 0);
        (void)shmdt((void*)counters);
        (void)shmctl(id, IPC_RMID, 0);
        return;
    }

    struct timespec req = { 0, 100000000 };
    int r = nanosleep(&req, 0);
    check_value(r == 0, r, "nanosleep wakes without a signal");
    int first = counters[0];
    int second = counters[1];
    check_value(first > 0, first, "the first spinner made progress");
    check_value(second > 0, second, "the second spinner made progress");

    kill(pid1, SIGKILL);
    kill(pid2, SIGKILL);
    (void)wait_status(pid1, 0);
    (void)wait_status(pid2, 0);
    check_value(shmdt((void*)counters) == 0, -1,
                "detach the preemption counters");
    check_value(shmctl(id, IPC_RMID, 0) == 0, -1,
                "remove the preemption segment");
}

/* Job control: stop, report with WUNTRACED, continue, report with
 * WCONTINUED. */
static void test_stop_continue(void)
{
    int pid = fork();
    if (pid == 0)
    {
        kill(getpid(), SIGSTOP);
        exit(4);
    }
    if (pid < 0)
        return;
    int status = wait_status(pid, WUNTRACED);
    check_value(WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP, status,
                "waitpid(WUNTRACED) reports a stopped child");

    int r = waitpid(pid, &status, WNOHANG | WUNTRACED);
    check_value(r == 0, r, "a stop is reported only once");

    r = kill(pid, SIGCONT);
    check_value(r == 0, r, "SIGCONT is sent");
    status = wait_status(pid, WCONTINUED);
    check_value(WIFCONTINUED(status), status,
                "waitpid(WCONTINUED) reports the continue");

    status = wait_status(pid, 0);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 4, code, "a continued child runs to its exit");
    printf("[selftest] job control: stop/continue ok\n");

    /* SIGTSTP stops by default too, and SIGKILL ends a stopped child. */
    pid = fork();
    if (pid == 0)
    {
        kill(getpid(), SIGTSTP);
        exit(1);
    }
    status = wait_status(pid, WUNTRACED);
    check_value(WIFSTOPPED(status) && WSTOPSIG(status) == SIGTSTP, status,
                "SIGTSTP stops by default");
    kill(pid, SIGKILL);
    status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL, status,
                "SIGKILL ends a stopped child");
}

/* Process groups: the parent moves two children into a new group, signals
 * the group and reaps it with waitpid(-pgid). */
static void test_process_groups(void)
{
    check_value(getpgrp() == 1, getpgrp(), "init leads process group 1");

    int a = fork();
    if (a == 0)
    {
        char c;
        read(0, &c, 1);
        exit(1);
    }
    int b = fork();
    if (b == 0)
    {
        char c;
        read(0, &c, 1);
        exit(1);
    }
    if (a < 0 || b < 0)
        return;

    int r = setpgid(a, a);
    check_value(r == 0, r, "setpgid creates a group for a child");
    r = setpgid(b, a);
    check_value(r == 0, r, "setpgid moves a child into that group");
    check_value(getpgid(b) == a, getpgid(b), "getpgid reports the group");

    r = kill(-a, SIGTERM);
    check_value(r == 0, r, "kill(-pgid) signals the group");
    int reaped = 0;
    for (int i = 0; i < 2; i++)
    {
        int status = -1;
        int pid = waitpid(-a, &status, 0);
        if ((pid == a || pid == b) && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGTERM)
            reaped++;
    }
    check_value(reaped == 2, reaped, "every group member got the signal");
}

/* ---- Signal security probes -------------------------------------------- */

/* Handlers and restorers run in ring 3, so the kernel must refuse kernel
 * addresses; SIGKILL/SIGSTOP cannot be caught; pointers are validated. */
static void test_sec_sigaction(void)
{
    struct sigaction act;
    act.sa_handler = (sighandler_t)0x00100000; /* kernel image */
    act.sa_mask = 0;
    act.sa_flags = 0;
    act.sa_restorer = 0;
    int r = dit_syscall(SYS_sigaction, SIGUSR1, (unsigned int)&act, 0, 0, 0);
    check_value(r == -EINVAL, r, "security: kernel handler is -EINVAL");

    act.sa_handler = count_signal;
    act.sa_restorer = (void (*)(void))0x00100000;
    r = dit_syscall(SYS_sigaction, SIGUSR1, (unsigned int)&act, 0, 0, 0);
    check_value(r == -EINVAL, r, "security: kernel restorer is -EINVAL");

    r = install(SIGKILL, count_signal, 0);
    check_value(r == -EINVAL, r, "security: SIGKILL cannot be caught");
    r = install(SIGSTOP, SIG_IGN, 0);
    check_value(r == -EINVAL, r, "security: SIGSTOP cannot be ignored");
    r = install(NSIG, count_signal, 0);
    check_value(r == -EINVAL, r, "security: sigaction(NSIG) is -EINVAL");
    r = install(SIGUSR1, count_signal, 0x00000004u /* unknown flag */);
    check_value(r == -EINVAL, r, "security: unknown sa_flags are -EINVAL");

    /* The wrapper copies *act first, so call the kernel directly. */
    r = dit_syscall(SYS_sigaction, SIGUSR1, 0x00100000u, 0, 0, 0);
    check_value(r == -EFAULT, r, "security: sigaction act in kernel memory");
    r = dit_syscall(SYS_sigaction, SIGUSR1, 0, 0x00100000u, 0, 0);
    check_value(r == -EFAULT, r, "security: sigaction old in kernel memory");
    r = dit_syscall(SYS_sigprocmask, 7, 0, 0, 0, 0);
    check_value(r == 0, r, "sigprocmask ignores how without a set");
    sigset_t set = 0;
    r = sigprocmask(7, &set, 0);
    check_value(r == -EINVAL, r, "security: sigprocmask bad how is -EINVAL");
    r = dit_syscall(SYS_sigpending, 0x00100000u, 0, 0, 0, 0);
    check_value(r == -EFAULT, r, "security: sigpending into kernel memory");
}

/* Mirrors sched::SignalFrame (kernel/include/sched/signal.hpp). */
struct dit_signal_frame
{
    unsigned int magic, signo, eip, eflags, esp;
    unsigned int edi, esi, ebp, ebx, edx, ecx, eax;
    unsigned int saved_mask;
};
#define DIT_SIGNAL_FRAME_MAGIC 0x51A1F00Du

static volatile struct dit_signal_frame g_forged;
static unsigned int g_forged_stack[256];

/* Only reachable through the forged frame. With IOPL 0, cli faults. */
static void forged_target(void)
{
    __asm__ volatile("cli");
    exit(0);
}

/* sigreturn trusts nothing in the frame: a forged one asking for IOPL 3
 * with interrupts off must not grant either (CVE-class: sigreturn-oriented
 * privilege escalation). If it did, cli would succeed and exit(0). */
static void test_sec_sigreturn_forged(void)
{
    int pid = fork();
    if (pid == 0)
    {
        g_forged.magic = DIT_SIGNAL_FRAME_MAGIC;
        g_forged.eip = (unsigned int)forged_target;
        g_forged.esp = (unsigned int)&g_forged_stack[200];
        g_forged.eflags = 0x3002u; /* IOPL 3, IF clear */
        __asm__ volatile("mov %0, %%esp\n\t"
                         "mov %1, %%eax\n\t"
                         "int $0x80"
                         :
                         : "r"(&g_forged), "i"(SYS_sigreturn)
                         : "eax", "memory");
        exit(1);
    }
    int status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, status,
                "security: sigreturn cannot grant IOPL or clear IF");

    /* A frame with a bad magic (or no frame at all) kills the caller. */
    pid = fork();
    if (pid == 0)
    {
        g_forged.magic = 0;
        __asm__ volatile("mov %0, %%esp\n\t"
                         "mov %1, %%eax\n\t"
                         "int $0x80"
                         :
                         : "r"(&g_forged), "i"(SYS_sigreturn)
                         : "eax", "memory");
        exit(1);
    }
    status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, status,
                "security: a bad sigreturn frame is SIGSEGV");

    /* A frame pointing EIP into the kernel is refused the same way. */
    pid = fork();
    if (pid == 0)
    {
        g_forged.magic = DIT_SIGNAL_FRAME_MAGIC;
        g_forged.eip = 0x00100000u;
        g_forged.esp = (unsigned int)&g_forged_stack[200];
        g_forged.eflags = 0x202u;
        __asm__ volatile("mov %0, %%esp\n\t"
                         "mov %1, %%eax\n\t"
                         "int $0x80"
                         :
                         : "r"(&g_forged), "i"(SYS_sigreturn)
                         : "eax", "memory");
        exit(1);
    }
    status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV, status,
                "security: sigreturn to a kernel EIP is SIGSEGV");
}

/* Group signals and setpgid obey the same permission rules as kill():
 * a child cannot reach init's group members or invent a group. */
static void test_sec_job_control(void)
{
    /* A sibling's group holds no descendant of the caller. */
    int victim = fork();
    if (victim == 0)
    {
        char c;
        read(0, &c, 1);
        exit(1);
    }
    if (victim < 0)
        return;
    setpgid(victim, victim);

    int pid = fork();
    if (pid == 0)
    {
        int ok = 1;
        if (kill(-victim, 0) != -EPERM)
            ok = 0;
        if (kill(-victim, SIGKILL) != -EPERM)
            ok = 0;
        /* A child cannot move its parent or a sibling. */
        if (setpgid(1, 0) != -ESRCH || setpgid(victim, 0) != -ESRCH)
            ok = 0;
        /* Joining a group nobody has is refused. */
        if (setpgid(0, 4242) != -EPERM)
            ok = 0;
        if (setpgid(-1, 0) != -EINVAL)
            ok = 0;
        exit(ok ? 0 : 1);
    }
    int status = wait_status(pid, 0);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    check_value(code == 0, code, "security: job-control permission checks");
    kill(victim, SIGKILL);
    status = wait_status(victim, 0);
    check(WIFSIGNALED(status), "the group-permission victim survived");

    int r = waitpid(-1, 0, 0x100);
    check_value(r == -EINVAL, r, "security: unknown waitpid options");
}

/* ---- Pipes, descriptors, working directory ------------------------------ */

static int str_eq(const char* a, const char* b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }
    return *a == *b;
}

/* Read @fd to EOF into @buf (NUL-terminated); returns the byte count. */
static int read_all(int fd, char* buf, int cap)
{
    int total = 0;
    for (;;)
    {
        int n = read(fd, buf + total, (unsigned)(cap - 1 - total));
        if (n <= 0)
            break;
        total += n;
        if (total >= cap - 1)
            break;
    }
    buf[total] = '\0';
    return total;
}

enum
{
    BIG_TRANSFER = 3 * 4096 + 100 /* more than the pipe holds */
};

/* Data written to one end comes out of the other; EOF once every writer
 * is gone; a writer blocks while the pipe is full. */
static void test_pipe(void)
{
    int p[2] = { -1, -1 };
    int r = pipe(p);
    check_value(r == 0, r, "pipe succeeds");
    if (r != 0)
        return;
    check(p[0] >= 0 && p[1] >= 0 && p[0] != p[1], "pipe returns two fds");

    r = write(p[1], "abc", 3);
    check_value(r == 3, r, "write into a pipe");
    char buf[8] = { 0 };
    r = read(p[0], buf, sizeof(buf));
    check_value(r == 3 && buf[0] == 'a' && buf[2] == 'c', r,
                "read back from a pipe");
    close(p[1]);
    r = read(p[0], buf, sizeof(buf));
    check_value(r == 0, r, "EOF once the write end is closed");
    close(p[0]);

    /* More data than the buffer holds: the child's writes must block until
     * the parent drains, and nothing may be lost or reordered. */
    if (pipe(p) != 0)
        return;
    int pid = fork();
    if (pid == 0)
    {
        close(p[0]);
        char chunk[1000];
        int sent = 0;
        while (sent < BIG_TRANSFER)
        {
            int n = BIG_TRANSFER - sent;
            if (n > (int)sizeof(chunk))
                n = (int)sizeof(chunk);
            for (int i = 0; i < n; i++)
                chunk[i] = (char)((sent + i) * 7);
            if (write(p[1], chunk, (unsigned)n) != n)
                exit(1);
            sent += n;
        }
        exit(0);
    }
    close(p[1]);
    int got = 0;
    int ordered = 1;
    char in[300];
    for (;;)
    {
        int n = read(p[0], in, sizeof(in));
        if (n <= 0)
            break;
        for (int i = 0; i < n; i++)
            if (in[i] != (char)((got + i) * 7))
                ordered = 0;
        got += n;
    }
    close(p[0]);
    int status = wait_status(pid, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "the pipe writer finished");
    check_value(got == BIG_TRANSFER && ordered, got,
                "a pipe carries more than its capacity in order");
    printf("[selftest] pipe: %d bytes through a pipe\n", got);
}

/* M28: one read() moves a full kernel bounce chunk, not a fixed 256 bytes;
 * cat uses the same buffer size. A pipe with one chunk queued must hand it
 * all back in a single call, unchanged. */
static void test_bounce_buffer(void)
{
    int before = failures;
    int p[2];
    int r = pipe(p);
    check_value(r == 0, r, "pipe for the bounce-buffer test");
    if (r != 0)
        return;

    char out[DIT_SYSCALL_BOUNCE_SIZE];
    char in[DIT_SYSCALL_BOUNCE_SIZE];
    for (int i = 0; i < (int)sizeof(out); i++)
        out[i] = (char)(i * 7 + 1);

    r = write(p[1], out, (unsigned)sizeof(out));
    check_value(r == (int)sizeof(out), r, "one write moves a bounce chunk");

    r = read(p[0], in, (unsigned)sizeof(in));
    check_value(r == (int)sizeof(in), r,
                "one read returns the whole bounce chunk");

    int same = (r == (int)sizeof(in));
    for (int i = 0; same && i < (int)sizeof(in); i++)
        if (in[i] != out[i])
            same = 0;
    check(same, "the bounce chunk arrives intact");

    close(p[1]);
    close(p[0]);
    if (failures == before)
        printf("[selftest] bounce: %d bytes per read\n", (int)sizeof(in));
}

/* Writing to a pipe nobody reads is SIGPIPE, or -EPIPE when ignored. */
static void test_pipe_epipe(void)
{
    int p[2];
    if (pipe(p) != 0)
        return;
    close(p[0]);
    int pid = fork();
    if (pid == 0)
    {
        write(p[1], "x", 1);
        exit(1);
    }
    int status = wait_status(pid, 0);
    check_value(WIFSIGNALED(status) && WTERMSIG(status) == SIGPIPE, status,
                "writing to a closed pipe raises SIGPIPE");

    install(SIGPIPE, SIG_IGN, 0);
    int r = write(p[1], "x", 1);
    check_value(r == -EPIPE, r, "with SIGPIPE ignored the write is -EPIPE");
    install(SIGPIPE, SIG_DFL, 0);
    close(p[1]);
}

/* dup2 redirects a child's stdout into a pipe; dup takes the lowest fd. */
static void test_dup(void)
{
    int p[2];
    if (pipe(p) != 0)
        return;
    int pid = fork();
    if (pid == 0)
    {
        if (dup2(p[1], 1) != 1)
            exit(1);
        close(p[0]);
        close(p[1]);
        printf("dup2-ok");
        exit(0);
    }
    close(p[1]);
    char buf[32];
    read_all(p[0], buf, sizeof(buf));
    close(p[0]);
    wait_status(pid, 0);
    check(str_eq(buf, "dup2-ok"), "dup2 redirects stdout into a pipe");

    /* close(0) frees the slot: open() then reuses it (lowest free fd). */
    int saved = dup(0);
    check_value(saved >= 3, saved, "dup returns a new fd");
    close(0);
    int fd = open("/hello.txt", 0);
    check_value(fd == 0, fd, "open reuses the lowest free fd");
    close(fd);
    int r = dup2(saved, 0);
    check_value(r == 0, r, "dup2 restores stdin");
    close(saved);
    struct stat st = { 0 };
    check(fstat(0, &st) == 0 && S_ISCHR(st.st_mode), "stdin is the console");
}

/* open() must store its access mode: a file opened O_RDONLY cannot be
 * written (the seeded /greeter image was the target) and one opened
 * O_WRONLY cannot be read. Rewriting the same bytes proves the positive
 * path without changing hello.txt for later tests. */
static void test_open_flags(void)
{
    int before = failures;
    char original[64];
    int fd = open("/hello.txt", O_RDONLY);
    check_value(fd >= 0, fd, "open /hello.txt O_RDONLY");
    if (fd < 0)
        return;
    int n = read(fd, original, sizeof(original));
    check(n > 0, "read a read-only file");
    if (n <= 0)
    {
        close(fd);
        return;
    }
    int r = write(fd, "X", 1);
    check_value(r == -EBADF, r, "write on an O_RDONLY fd is -EBADF");
    close(fd);

    fd = open("/hello.txt", O_WRONLY);
    check_value(fd >= 0, fd, "open /hello.txt O_WRONLY");
    if (fd < 0)
        return;
    char byte = 0;
    r = read(fd, &byte, 1);
    check_value(r == -EBADF, r, "read on an O_WRONLY fd is -EBADF");
    r = write(fd, original, (unsigned)n);
    check_value(r == n, r, "write on an O_WRONLY fd succeeds");
    close(fd);

    fd = open("/hello.txt", O_RDONLY);
    check_value(fd >= 0, fd, "reopen /hello.txt after the write test");
    if (fd >= 0)
    {
        char after[64];
        int m = read(fd, after, sizeof(after));
        check(m == n, "the write did not change the file size");
        int same = m == n;
        for (int i = 0; same && i < n; i++)
            same = after[i] == original[i];
        check(same, "the O_WRONLY write reached the file");
        close(fd);
    }

    r = open("/hello.txt", O_ACCMODE);
    check_value(r == -EINVAL, r, "open rejects an invalid access mode");
    r = open("/hello.txt", O_NONBLOCK);
    check_value(r == -EINVAL, r, "open rejects an unimplemented flag");

    if (failures == before)
        printf("[selftest] open flags: access modes enforced\n");
}

/* O_CREAT/O_EXCL/O_TRUNC/O_APPEND are what the shell's redirections use;
 * exercise the create, truncate and append cycle on one file. */
static void test_open_create(void)
{
    int before = failures;
    int fd = open("/create-test", O_WRONLY | O_CREAT | O_TRUNC);
    check_value(fd >= 0, fd, "open O_CREAT creates a file");
    if (fd >= 0)
    {
        int r = write(fd, "abc", 3);
        check_value(r == 3, r, "write to a created file");
        close(fd);
    }

    fd = open("/create-test", O_RDONLY);
    check_value(fd >= 0, fd, "reopen the created file");
    if (fd >= 0)
    {
        char buf[8] = { 0 };
        int r = read(fd, buf, sizeof(buf));
        check_value(r == 3, r, "read back the created file");
        check(r == 3 && buf[0] == 'a' && buf[1] == 'b' && buf[2] == 'c',
              "created file has the written bytes");
        close(fd);
    }

    /* O_TRUNC empties an existing file. */
    fd = open("/create-test", O_WRONLY | O_TRUNC);
    check_value(fd >= 0, fd, "open O_TRUNC on an existing file");
    if (fd >= 0)
        close(fd);
    fd = open("/create-test", O_RDONLY);
    if (fd >= 0)
    {
        char byte = 0;
        int r = read(fd, &byte, 1);
        check_value(r == 0, r, "O_TRUNC leaves an empty file");
        close(fd);
    }

    /* O_APPEND writes at EOF even though open() starts at offset 0. */
    fd = open("/create-test", O_WRONLY | O_APPEND);
    check_value(fd >= 0, fd, "open O_APPEND");
    if (fd >= 0)
    {
        int r = write(fd, "de", 2);
        check_value(r == 2, r, "write through O_APPEND");
        close(fd);
    }
    fd = open("/create-test", O_RDONLY);
    if (fd >= 0)
    {
        char buf[8] = { 0 };
        int r = read(fd, buf, sizeof(buf));
        check_value(r == 2, r, "read back the appended file");
        check(r == 2 && buf[0] == 'd' && buf[1] == 'e',
              "O_APPEND wrote at the end");
        close(fd);
    }

    /* O_CREAT without O_TRUNC keeps the existing contents. */
    fd = open("/create-test", O_WRONLY | O_CREAT);
    check_value(fd >= 0, fd, "open O_CREAT on an existing file");
    if (fd >= 0)
    {
        int r = write(fd, "X", 1);
        check_value(r == 1, r, "write through O_CREAT without O_TRUNC");
        close(fd);
    }
    fd = open("/create-test", O_RDONLY);
    if (fd >= 0)
    {
        char buf[8] = { 0 };
        int r = read(fd, buf, sizeof(buf));
        check(r == 2 && buf[0] == 'X' && buf[1] == 'e',
              "O_CREAT without O_TRUNC kept the file contents");
        close(fd);
    }

    int r = open("/create-test", O_WRONLY | O_CREAT | O_EXCL);
    check_value(r == -EEXIST, r,
                "O_CREAT|O_EXCL on an existing file is -EEXIST");
    r = open("/create-test", O_RDONLY | O_TRUNC);
    check_value(r == -EINVAL, r, "O_TRUNC requires write access");
    r = open("/create-test", O_RDONLY | O_APPEND);
    check_value(r == -EINVAL, r, "O_APPEND requires write access");
    r = open("/create-test", O_WRONLY | O_EXCL);
    check_value(r == -EINVAL, r, "O_EXCL requires O_CREAT");
    r = open("/no-such-dir/create-test", O_WRONLY | O_CREAT);
    check_value(r == -ENOENT, r, "O_CREAT with a missing parent is -ENOENT");
    r = open("/", O_WRONLY | O_TRUNC);
    check_value(r == -EISDIR, r, "O_TRUNC on a directory is -EISDIR");
    r = open("/", O_WRONLY);
    check_value(r == -EISDIR, r, "a directory cannot be opened writable");

    /* O_CREAT goes through the same path normalisation as every other
     * syscall: ".." is folded and clamped at the root before vfs_create. */
    r = open("/../../open-escape", O_WRONLY | O_CREAT | O_TRUNC);
    check_value(r >= 0, r, "O_CREAT normalises .. against the root");
    if (r >= 0)
        close(r);
    fd = open("/open-escape", O_RDONLY);
    check_value(fd >= 0, fd, "the file created with .. landed in /");
    if (fd >= 0)
        close(fd);

    if (failures == before)
        printf("[selftest] open create/truncate/append: ok\n");
}

/* mkdir()/unlink() are the first calls that mutate the directory tree.
 * Directories are never freed (no rmdir yet), so this test creates a fixed
 * small number and leaves them in place. */
static void test_mkdir_unlink(void)
{
    int before = failures;

    int r = mkdir("/selfdir", 0755);
    check_value(r == 0, r, "mkdir creates a directory");
    struct stat st = { 0 };
    r = stat("/selfdir", &st);
    check_value(r == 0, r, "stat of a created directory");
    check(S_ISDIR(st.st_mode), "the created entry is a directory");
    check((st.st_mode & 0777) == 0755, "mkdir applies permission bits");

    r = mkdir("/selfdir", 0700);
    check_value(r == -EEXIST, r, "mkdir on an existing entry is -EEXIST");

    int fd = open("/selfdir/file", O_WRONLY | O_CREAT | O_TRUNC);
    check_value(fd >= 0, fd, "O_CREAT inside a created directory");
    if (fd >= 0)
    {
        int w = write(fd, "x", 1);
        check_value(w == 1, w, "write inside a created directory");
        close(fd);
    }

    r = unlink("/selfdir/file");
    check_value(r == 0, r, "unlink removes a file");
    r = stat("/selfdir/file", &st);
    check_value(r == -ENOENT, r, "stat after unlink is -ENOENT");
    r = unlink("/selfdir/file");
    check_value(r == -ENOENT, r, "unlink of a missing file is -ENOENT");

    r = unlink("/selfdir");
    check_value(r == -EISDIR, r, "unlink of a directory is -EISDIR");
    /* path_normalize() strips a trailing slash before the VFS sees it, so
     * this names the directory; the VFS check still covers direct callers. */
    r = unlink("/selfdir/");
    check_value(r == -EISDIR, r,
                "unlink of a directory with a slash is -EISDIR");
    r = mkdir("/selfdir/", 0755);
    check_value(r == -EEXIST, r, "mkdir of an existing dir with a slash");
    r = mkdir("/", 0755);
    check_value(r == -EINVAL, r, "mkdir of the root is -EINVAL");
    r = mkdir("/no-such-dir/child", 0755);
    check_value(r == -ENOENT, r, "mkdir with a missing parent is -ENOENT");
    r = mkdir("/hello.txt/child", 0755);
    check_value(r == -ENOTDIR, r, "mkdir below a file is -ENOTDIR");

    /* The caller's mode cannot change the file type, and only permission
     * bits are stored. */
    r = mkdir("/mode-dir", 0xFFFFFFFFu);
    check_value(r == 0, r, "mkdir accepts a full 32-bit mode");
    if (r == 0)
    {
        struct stat md = { 0 };
        r = stat("/mode-dir", &md);
        check_value(r == 0, r, "stat of the mode-test directory");
        check(S_ISDIR(md.st_mode), "mkdir mode cannot change the file type");
        check((md.st_mode & 0777) == 0777, "mkdir masks to permission bits");
    }

    if (failures == before)
        printf("[selftest] mkdir/unlink: ok\n");
}

/* Negative probes for the two new path syscalls: user pointers, wrapping
 * pointers, over-long paths and the "."/".." final components. */
static void test_sec_fs_mutation(void)
{
    int r = mkdir((const char*)0x00100000, 0755);
    check_value(r == -EFAULT, r, "security: mkdir path in kernel memory");
    r = unlink((const char*)0x00100000);
    check_value(r == -EFAULT, r, "security: unlink path in kernel memory");
    r = mkdir((const char*)0xFFFFFFF0u, 0755);
    check_value(r == -EFAULT, r, "security: mkdir wrapping path pointer");
    r = unlink((const char*)0xFFFFFFF0u);
    check_value(r == -EFAULT, r, "security: unlink wrapping path pointer");
    r = mkdir((const char*)0, 0755);
    check_value(r == -EFAULT, r, "security: mkdir NULL path");
    r = unlink((const char*)0);
    check_value(r == -EFAULT, r, "security: unlink NULL path");
    r = unlink("/");
    check_value(r == -EINVAL, r, "security: unlink of the root is -EINVAL");

    static char long_path[300];
    for (int i = 0; i < (int)sizeof(long_path) - 1; i++)
        long_path[i] = (i % 2) ? '/' : 'a';
    long_path[sizeof(long_path) - 1] = '\0';
    r = mkdir(long_path, 0755);
    check_value(r == -ENAMETOOLONG, r, "security: over-long mkdir path");
    r = unlink(long_path);
    check_value(r == -ENAMETOOLONG, r, "security: over-long unlink path");

    /* "." and ".." normalise to the working directory (the root here), which
     * unlink refuses as the root and mkdir refuses as a non-plain name. */
    r = unlink(".");
    check_value(r == -EINVAL, r,
                "security: unlink of . at the root is -EINVAL");
    r = unlink("..");
    check_value(r == -EINVAL, r,
                "security: unlink of .. at the root is -EINVAL");
    r = mkdir(".", 0755);
    check_value(r == -EINVAL, r, "security: mkdir of . is -EINVAL");
    r = mkdir("..", 0755);
    check_value(r == -EINVAL, r, "security: mkdir of .. is -EINVAL");
}

/* close() must release the file, not just the slot (the slot was cleared
 * before the file was released, leaking it). The kernel heap is 256 KiB,
 * so a leak runs these loops out of memory. */
static void test_fd_leaks(void)
{
    int failed = -1;
    for (int i = 0; i < 1500; i++)
    {
        int fd = open("/hello.txt", 0);
        if (fd < 0 || close(fd) != 0)
        {
            failed = i;
            break;
        }
    }
    check_value(failed < 0, failed, "open/close does not leak files");

    failed = -1;
    for (int i = 0; i < 150; i++)
    {
        int p[2];
        if (pipe(p) != 0 || close(p[0]) != 0 || close(p[1]) != 0)
        {
            failed = i;
            break;
        }
    }
    check_value(failed < 0, failed, "pipe/close does not leak pipes");
}

/* Sessions (L22): setsid() makes a non-group-leader its own session and
 * group leader, a group leader cannot setsid, and neither setpgid nor
 * tcsetpgrp may cross the session boundary — the console belongs to its
 * controlling session. The grandchild checks the leader rule (it can become
 * one without breaking the child's setsid) and reports over its own pipe;
 * the child then checks its new session and the cross-session rejections,
 * and the parent checks that the child is untouchable across the boundary
 * while it is still alive. */
static void test_sessions(void)
{
    int results[2]; /* child -> parent: its new sid and verdict */
    int ack[2]; /* parent -> child: checks done, may exit */
    int gc[2]; /* grandchild -> child: its verdict */
    if (pipe(results) != 0 || pipe(ack) != 0 || pipe(gc) != 0)
    {
        check(0, "pipes for sessions");
        return;
    }

    int pid = fork();
    check_value(pid >= 0, pid, "fork for sessions");
    if (pid == 0)
    {
        close(results[0]);
        close(ack[1]);
        /* gc[1] stays open here: the grandchild below inherits it, and the
         * read end would see EOF as soon as the last write end closes. */

        int mypid = getpid();
        int code = 0;

        /* Leave the boot session: a non-leader may setsid. */
        if (setsid() != 0)
            code = 2;
        else if (getsid(0) != mypid || getpgid(0) != mypid)
            code = 3;

        /* The grandchild becomes a group leader, then must not setsid. It
         * runs while this process blocks on its verdict. */
        int gcpid = fork();
        if (gcpid == 0)
        {
            close(results[1]);
            close(ack[0]);
            close(ack[1]);
            close(gc[0]);
            int verdict = 0;
            if (setpgid(0, 0) != 0)
                verdict = 4;
            else if (setsid() != -EPERM)
                verdict = 5;
            (void)write(gc[1], &verdict, sizeof(verdict));
            exit(0);
        }
        int gc_verdict = 0;
        if (read(gc[0], &gc_verdict, sizeof(gc_verdict)) !=
            (int)sizeof(gc_verdict))
            code = code ? code : 4;
        else if (gc_verdict != 0)
            code = gc_verdict;
        close(gc[0]);
        close(gc[1]);
        /* Reap the grandchild: it exited right after its verdict, and a
         * zombie reparented to init on this process's exit would send a
         * stray SIGCHLD that derails the orphan test later. */
        if (gcpid > 0)
        {
            int gc_status = 0;
            if (waitpid(gcpid, &gc_status, 0) != gcpid || gc_status != 0)
                code = code ? code : 10;
        }

        /* The console cannot be handed across the session boundary, even
         * with SIGTTOU ignored. */
        install(SIGTTOU, SIG_IGN, 0);
        int setpgrp_r = ioctl(1, TTY_IOC_SETPGRP, 1);
        if (code == 0 && setpgrp_r != -EPERM)
            code = 7;
        /* Joining the boot session's group is out of bounds, too. */
        int join_r = setpgid(0, 1);
        if (code == 0 && join_r != -EPERM)
            code = 8;

        (void)write(results[1], &mypid, sizeof(mypid));
        (void)write(results[1], &code, sizeof(code));
        /* Stay alive until the parent has tried its cross-session moves. */
        char b;
        if (read(ack[0], &b, 1) != 1)
            code = code ? code : 9;
        exit(code);
    }
    if (pid < 0)
    {
        close(results[0]);
        close(results[1]);
        close(ack[0]);
        close(ack[1]);
        close(gc[0]);
        close(gc[1]);
        return;
    }

    close(results[1]);
    close(ack[0]);
    close(gc[0]);
    close(gc[1]);

    int sid = 0;
    int code = 0;
    if (read(results[0], &sid, sizeof(sid)) != (int)sizeof(sid) ||
        read(results[0], &code, sizeof(code)) != (int)sizeof(code))
        check(0, "session child reported");
    else
    {
        check_value(code == 0, code, "child session checks pass");
        check_value(getsid(pid) == sid, getsid(pid),
                    "getsid reports the child's new session");
        check_value(getpgid(pid) == pid, getpgid(pid),
                    "setsid made the child a group leader");

        /* The child moved to another session: the parent cannot move it
         * again, neither into an existing group nor into a new one. */
        int join_r = setpgid(pid, 1);
        check_value(join_r == -EPERM, join_r,
                    "setpgid cannot cross the session boundary");
        int new_r = setpgid(pid, 0);
        check_value(new_r == -EPERM, new_r,
                    "setpgid cannot create a group in another session");

        /* Within the controlling session the handover still works. */
        int fg = ioctl(1, TTY_IOC_GETPGRP, 0);
        check_value(fg == 1, fg, "the console starts in the boot session");
        int handover = ioctl(1, TTY_IOC_SETPGRP, fg);
        check_value(handover == 0, handover,
                    "tcsetpgrp within the session works");
    }

    char b = 'x';
    (void)write(ack[1], &b, 1);
    int status = wait_status(pid, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "session child exits cleanly");
    close(results[0]);
    close(ack[1]);
    install(SIGTTOU, SIG_DFL, 0);
    printf("[selftest] sessions: setsid/boundary ok\n");
}

/* chdir/getcwd and relative paths resolve against the working directory. */
static void test_cwd(void)
{
    char buf[64];
    int r = getcwd(buf, sizeof(buf));
    check_value(r == 2 && str_eq(buf, "/"), r, "init starts in /");

    r = chdir("home");
    check_value(r == 0, r, "chdir to a relative directory");
    getcwd(buf, sizeof(buf));
    check(str_eq(buf, "/home"), "getcwd reports /home");
    int fd = open("notes.txt", 0);
    check_value(fd >= 0, fd, "relative open resolves in the cwd");
    if (fd >= 0)
        close(fd);
    struct stat st = { 0 };
    r = stat("../hello.txt", &st);
    check_value(r == 0, r, "stat resolves .. against the cwd");

    /* A child's chdir is its own. */
    int pid = fork();
    if (pid == 0)
    {
        char child[64];
        int ok = getcwd(child, sizeof(child)) > 0 && str_eq(child, "/home");
        exit(ok && chdir("/") == 0 ? 0 : 1);
    }
    int status = wait_status(pid, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "fork inherits the cwd");
    getcwd(buf, sizeof(buf));
    check(str_eq(buf, "/home"), "a child's chdir does not move the parent");

    r = chdir("..");
    check_value(r == 0, r, "chdir ..");
    getcwd(buf, sizeof(buf));
    check(str_eq(buf, "/"), "chdir .. returns to /");

    r = chdir("/hello.txt");
    check_value(r == -ENOTDIR, r, "chdir to a file is -ENOTDIR");
    r = chdir("/no-such-dir");
    check_value(r == -ENOENT, r, "chdir to a missing dir is -ENOENT");
    r = chdir("");
    check_value(r == -ENOENT, r, "chdir(\"\") is -ENOENT");
    printf("[selftest] cwd: chdir/getcwd ok\n");
}

/* Job control on the console: a background read stops the reader with
 * SIGTTIN (or fails with -EIO when SIGTTIN is ignored), and tcsetpgrp
 * hands the terminal over. */
static void test_tty_job_control(void)
{
    int fg = tcgetpgrp(0);
    check_value(fg == 1, fg, "init owns the console");

    int pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        char c;
        read(0, &c, 1);
        exit(1);
    }
    setpgid(pid, pid);
    int status = wait_status(pid, WUNTRACED);
    check_value(WIFSTOPPED(status) && WSTOPSIG(status) == SIGTTIN, status,
                "a background read stops with SIGTTIN");
    kill(pid, SIGKILL);
    wait_status(pid, 0);

    pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        install(SIGTTIN, SIG_IGN, 0);
        char c;
        exit(read(0, &c, 1) == -EIO ? 0 : 1);
    }
    setpgid(pid, pid);
    status = wait_status(pid, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "a background read with SIGTTIN ignored is -EIO");

    /* Hand the console to a child's group and take it back. init ignores
     * SIGTTOU while it is in the background, as a shell does. */
    install(SIGTTOU, SIG_IGN, 0);
    pid = fork();
    if (pid == 0)
        exit(tcgetpgrp(0) == getpgrp() ? 0 : 1);
    setpgid(pid, pid);
    int r = tcsetpgrp(0, pid);
    check_value(r == 0, r, "tcsetpgrp gives the console to a child group");
    status = wait_status(pid, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "the child sees itself in the foreground");
    r = tcsetpgrp(0, getpgrp());
    check_value(r == 0, r, "a background shell takes the console back");
    check_value(tcgetpgrp(0) == 1, tcgetpgrp(0), "init owns the console again");

    /* A background group without SIGTTOU ignored is stopped instead. */
    pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        install(SIGTTOU, SIG_DFL, 0); /* fork inherited init's SIG_IGN */
        tcsetpgrp(0, getpgrp());
        exit(1);
    }
    setpgid(pid, pid);
    status = wait_status(pid, WUNTRACED);
    check_value(WIFSTOPPED(status) && WSTOPSIG(status) == SIGTTOU, status,
                "tcsetpgrp from the background stops with SIGTTOU");
    kill(pid, SIGKILL);
    wait_status(pid, 0);
    install(SIGTTOU, SIG_DFL, 0);
    check_value(tcgetpgrp(0) == 1, tcgetpgrp(0),
                "a stopped tcsetpgrp did not take the console");
    printf("[selftest] tty job control ok\n");
}

/* M41: init, blocked in read() like the shell at its prompt, must get
 * SIGCHLD when a zombie is reparented to it, or orphans pile up until the
 * next prompt. Chain: init -> A -> M -> G. G exits (a zombie of M), then M
 * exits, so G reaches init already dead. A only reports back afterwards, so
 * any SIGCHLD init sees before A's byte can only be G's. */
static void test_orphan_sigchld(void)
{
    int report[2];
    int hold[2]; /* keeps A alive until init has sampled the counter */
    if (pipe(report) != 0)
        return;
    if (pipe(hold) != 0)
    {
        close(report[0]);
        close(report[1]);
        return;
    }
    g_sig_count = 0;
    install(SIGCHLD, count_signal, SA_RESTART);
    int a = fork();
    if (a == 0)
    {
        close(report[0]);
        close(hold[1]);
        int gone[2];
        if (pipe(gone) != 0)
            exit(1);
        int m = fork();
        if (m == 0)
        {
            int g = fork();
            if (g == 0)
            {
                close(gone[0]);
                exit(6); /* closing gone[1] at exit wakes M */
            }
            close(gone[1]);
            sync_wait(gone[0]); /* EOF once G has exited */
            exit(0); /* G, a zombie, is reparented to init */
        }
        close(gone[0]);
        close(gone[1]);
        waitpid(m, 0, 0);
        write(report[1], "x", 1);
        /* No preemption: without this, A's own exit would signal init
         * before init looks at the counter. */
        sync_wait(hold[0]);
        exit(0);
    }
    close(report[1]);
    close(hold[0]);
    if (a < 0)
    {
        close(report[0]);
        close(hold[1]);
        install(SIGCHLD, SIG_DFL, 0);
        return;
    }
    /* SA_RESTART: the handler runs and the read carries on, as in the
     * shell. */
    sync_wait(report[0]);
    int before_a_exits = g_sig_count;
    close(report[0]);
    close(hold[1]); /* A sees EOF and exits */

    int reaped = 0;
    int orphan_code = -1;
    for (int i = 0; i < 2; i++)
    {
        int status = -1;
        int pid = waitpid(-1, &status, 0);
        if (pid > 0)
            reaped++;
        if (pid > 0 && pid != a && WIFEXITED(status))
            orphan_code = WEXITSTATUS(status);
    }
    install(SIGCHLD, SIG_DFL, 0);
    check_value(before_a_exits >= 1, before_a_exits,
                "init blocked in read() gets SIGCHLD for a reparented zombie "
                "(M41)");
    check_value(reaped == 2, reaped, "init reaps its child and the orphan");
    check_value(orphan_code == 6, orphan_code, "the orphan keeps its status");
}

/* malloc() must refuse sizes that would wrap its arithmetic (M38). */
static void test_malloc_overflow(void)
{
    void* huge = malloc((size_t)-1);
    check(huge == 0, "malloc(SIZE_MAX) is NULL (M38)");
    free(huge);
    void* wrap = malloc((size_t)-4);
    check(wrap == 0, "malloc(SIZE_MAX - 3) is NULL (M38)");
    free(wrap);
    void* big = malloc(64 * 1024 + 1);
    check(big == 0, "malloc beyond the heap is NULL");
    free(big);
    char* p = (char*)malloc(16);
    check(p != 0, "a small malloc still succeeds");
    if (p)
        p[15] = 'x';
    free(p);
}

/* free() must recycle blocks instead of leaking them (M35). Before the
 * free list, 64 KiB of arena lasted only 16 rounds of malloc(4096). */
static void test_malloc_reuse(void)
{
    int before = failures;
    int ok = 1;
    for (int i = 0; i < 4096; i++)
    {
        void* p = malloc(4096);
        if (!p)
        {
            ok = 0;
            break;
        }
        free(p);
    }
    check(ok, "malloc/free in a loop does not leak (M35)");

    /* First-fit: a just-freed block is the first one large enough. */
    void* a = malloc(64);
    void* b = malloc(64);
    check(a != 0 && b != 0 && a != b, "two live allocations are distinct");
    free(a);
    void* reused = malloc(64);
    check(reused == a, "a freed block is reused");
    free(reused);
    free(b);

    /* Free two neighbours back to back, then request both at once. Only
     * free-time coalescing can serve it from the start of the heap. */
    void* c = malloc(64);
    void* d = malloc(64);
    check(c != 0 && d != 0, "three allocations before coalescing");
    free(d);
    free(c);
    void* merged = malloc(128);
    check(merged == c, "adjacent free blocks coalesce");

    free(merged);
    free(NULL); /* must stay a no-op */
    if (failures == before)
        printf("[selftest] malloc: reuse/coalesce ok\n");
}

/* M17: the raw wrappers keep returning -errno (the in-tree ABI), and the
 * POSIX errno variable mirrors the failure's absolute value. */
static void test_errno(void)
{
    int before = failures;

    errno = 0;
    int r = open("/no-such-errno-file", 0);
    check_value(r == -ENOENT, r, "open failure still returns -errno");
    check_value(errno == ENOENT, errno, "errno is ENOENT");

    errno = 0;
    r = read(-1, 0, 0);
    check_value(r == -EBADF, r, "read(-1) still returns -EBADF");
    check_value(errno == EBADF, errno, "errno is EBADF");

    errno = 0;
    r = read(0, (void*)0x00100000, 4);
    check_value(r == -EFAULT, r, "bad read buffer still returns -EFAULT");
    check_value(errno == EFAULT, errno, "errno is EFAULT");

    /* POSIX does not clear errno on success; only failures set it. */
    errno = 12345;
    r = getpid();
    check(r > 0, "getpid succeeds");
    check_value(errno == 12345, errno, "success leaves errno alone");

    if (failures == before)
        printf("[selftest] errno: raw -errno and errno agree\n");
}

/* ---- Descriptor and path security probes -------------------------------- */

static void test_sec_pipe_dup(void)
{
    int before = dup(0);
    close(before);

    int r = pipe((int*)0x00100000);
    check_value(r == -EFAULT, r, "security: pipe into kernel memory");
    r = pipe(0);
    check_value(r == -EFAULT, r, "security: pipe(NULL) is -EFAULT");
    int after = dup(0);
    close(after);
    check_value(after == before, after, "security: a failed pipe leaks no fd");

    r = dup2(0, 32);
    check_value(r == -EBADF, r, "security: dup2 past the table is -EBADF");
    r = dup2(-1, 3);
    check_value(r == -EBADF, r, "security: dup2(-1) is -EBADF");
    r = dup2(20, 3);
    check_value(r == -EBADF, r, "security: dup2 of a closed fd is -EBADF");
    r = dup(-1);
    check_value(r == -EBADF, r, "security: dup(-1) is -EBADF");
    r = close(32);
    check_value(r == -EBADF, r, "security: close past the table is -EBADF");

    int p[2];
    if (pipe(p) != 0)
        return;
    char c = 0;
    r = read(p[1], &c, 1);
    check_value(r == -EBADF, r, "security: reading a write end is -EBADF");
    r = write(p[0], &c, 1);
    check_value(r == -EBADF, r, "security: writing a read end is -EBADF");
    r = ioctl(p[0], TTY_IOC_GETMODE, 0);
    check_value(r == -ENOTTY, r, "security: tty ioctl on a pipe is -ENOTTY");
    char dents[DIT_DIRENT_SIZE];
    r = getdents(p[0], dents, sizeof(dents));
    check_value(r < 0, r, "security: getdents on a pipe fails cleanly");
    r = getdents(0, dents, sizeof(dents));
    check_value(r < 0, r, "security: getdents on the console fails cleanly");

    /* An inode-less file must still fill every byte of struct stat. */
    struct stat st;
    for (unsigned i = 0; i < sizeof(st); i++)
        ((unsigned char*)&st)[i] = 0xAA;
    r = fstat(p[0], &st);
    int leftover = 0;
    for (unsigned i = 0; i < sizeof(st); i++)
        if (((const unsigned char*)&st)[i] == 0xAA)
            leftover++;
    check_value(r == 0 && S_ISFIFO(st.st_mode) && leftover == 0, leftover,
                "security: fstat of a pipe writes every byte");
    close(p[0]);
    close(p[1]);
}

/* Pipes are the largest variable kernel-heap allocation. A process must not
 * be able to drain the 256 KiB heap with them: once the cap is reached the
 * kernel returns -ENOMEM, and fork() must still succeed because the cap
 * leaves headroom for task stacks (M46). */
static void test_sec_pipe_heap_cap(void)
{
    enum
    {
        MAX_TEST_PIPES = 16
    };
    int fds[MAX_TEST_PIPES][2];
    int made = 0;
    int r = 0;

    while (made < MAX_TEST_PIPES)
    {
        r = pipe(fds[made]);
        if (r != 0)
            break;
        made++;
    }

    /* The fd table alone would fail the 15th pipe with -EMFILE; the heap cap
     * has to bite first, and with room to spare for normal pipelines. */
    check_value(r == -ENOMEM, r, "security: the pipe cap returns -ENOMEM");
    check_value(made >= 4, made, "security: the pipe cap allows normal use");
    printf("[selftest] pipe cap: %d pipes then %d\n", made, r);

    /* The cap exists so memory pressure cannot break unrelated syscalls. */
    int pid = fork();
    check_value(pid >= 0, pid, "security: fork works at the pipe cap");
    if (pid == 0)
        exit(0);
    if (pid > 0)
    {
        int status = 0;
        int reaped = waitpid(pid, &status, 0);
        check_value(reaped == pid, reaped, "security: waitpid at the pipe cap");
    }

    for (int i = 0; i < made; i++)
    {
        close(fds[i][0]);
        close(fds[i][1]);
    }

    int again[2];
    r = pipe(again);
    check_value(r == 0, r, "security: closing pipes releases the cap");
    if (r == 0)
    {
        close(again[0]);
        close(again[1]);
    }
}

static void test_sec_paths(void)
{
    char buf[64];
    int r = getcwd((char*)0x00100000, 64);
    check_value(r == -EFAULT, r, "security: getcwd into kernel memory");
    r = getcwd(buf, 1);
    check_value(r == -ERANGE, r, "security: getcwd short buffer is -ERANGE");
    r = chdir((const char*)0x00100000);
    check_value(r == -EFAULT, r, "security: chdir path in kernel memory");
    r = open((const char*)0x00100000, O_RDONLY);
    check_value(r == -EFAULT, r, "security: open path in kernel memory");
    r = open((const char*)0x00100000, O_WRONLY | O_CREAT);
    check_value(r == -EFAULT, r, "security: O_CREAT path in kernel memory");
    r = open((const char*)0xFFFFFFF0u, O_RDONLY);
    check_value(r == -EFAULT, r, "security: open wrapping path pointer");
    r = open((const char*)0xFFFFFFF0u, O_WRONLY | O_CREAT);
    check_value(r == -EFAULT, r, "security: O_CREAT wrapping path pointer");

    static char long_path[300];
    for (int i = 0; i < (int)sizeof(long_path) - 1; i++)
        long_path[i] = (i % 2) ? '/' : 'a';
    long_path[sizeof(long_path) - 1] = '\0';
    r = chdir(long_path);
    check_value(r == -ENAMETOOLONG, r, "security: an over-long path");
    r = open(long_path, O_WRONLY | O_CREAT);
    check_value(r == -ENAMETOOLONG, r, "security: an over-long O_CREAT path");

    /* ".." never climbs above the root. */
    r = chdir("/../../..");
    check_value(r == 0, r, "chdir above the root stays at /");
    getcwd(buf, sizeof(buf));
    check(str_eq(buf, "/"), "security: .. cannot escape the root");

    r = tcsetpgrp(0, 4242);
    check_value(r == -EPERM, r, "security: tcsetpgrp to no group is -EPERM");
    r = tcsetpgrp(0, 0);
    check_value(r == -EINVAL, r, "security: tcsetpgrp(0) is -EINVAL");
}

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;

    test_memory();
    test_munmap_errno();
    test_fork();
    test_execve();
    test_stat();
    test_utils_image();
    test_kill();
    test_fault_signal();
    test_orphan_reparent();
    test_cow_copy_to_user();
    test_cow_frame_refcount();
    test_sec_stat_bad_pointers();
    test_sec_fstat_bad_fd();
    test_sec_stat_uninitialised();
    test_sec_kill_invalid();
    test_sec_kill_parent();
    test_signal_handler();
    test_signal_mask();
    test_sigsuspend();
    test_signal_eintr();
    test_sa_restart();
    test_sigchld();
    test_sigchld_autoreap();
    test_fault_signals();
    test_signal_spinning_child();
    test_nanosleep();
    test_setitimer();
    test_sec_time();
    test_shm();
    test_sec_shm();
    test_preemption();
    test_stop_continue();
    test_process_groups();
    test_sessions();
    test_sec_sigaction();
    test_sec_sigreturn_forged();
    test_sec_job_control();
    test_pipe();
    test_bounce_buffer();
    test_pipe_epipe();
    test_dup();
    test_open_flags();
    test_open_create();
    test_mkdir_unlink();
    test_sec_fs_mutation();
    test_fd_leaks();
    test_cwd();
    test_tty_job_control();
    test_sec_pipe_dup();
    test_sec_pipe_heap_cap();
    test_sec_paths();
    test_orphan_sigchld();
    test_malloc_overflow();
    test_malloc_reuse();
    test_errno();

    if (failures == 0)
        printf("[selftest] ok\n");
    else
        printf("[selftest] %d failure(s)\n", failures);

    userland_shell_main();
    return 0;
}
