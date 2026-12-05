// DIT-OS userland - multicall utilities (busybox-style)
//
// Only ELF files seeded into ramfs can be execve'd, so every utility lives in
// this one binary. The shell runs a bare applet name by exec'ing /utils with
// the same argv; argv[0] selects the applet. "utils <applet> ..." also works.

#include "errno.h"
#include "fcntl.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "sys/stat.h"
#include "syscall.h"
#include "time.h"
#include "unistd.h"

#define IO_BUFFER 512
#define DEFAULT_HEAD_LINES 10
#define MAX_SLEEP_SECONDS 86400

static int write_all(int fd, const char* buf, unsigned int len)
{
    unsigned int off = 0;
    while (off < len)
    {
        int w = write(fd, buf + off, len - off);
        if (w < 0)
        {
            if (w == -EINTR)
                continue;
            return w;
        }
        if (w == 0)
            return -EIO;
        off += (unsigned int)w;
    }
    return 0;
}

static void write_str(int fd, const char* s)
{
    (void)write_all(fd, s, (unsigned int)strlen(s));
}

static const char* err_text(int err)
{
    switch (err)
    {
    case ENOENT:
        return "No such file or directory";
    case EEXIST:
        return "File exists";
    case ENOTDIR:
        return "Not a directory";
    case EISDIR:
        return "Is a directory";
    case EACCES:
        return "Permission denied";
    case ENOSPC:
        return "No space left on device";
    case ENOMEM:
        return "Out of memory";
    case ENAMETOOLONG:
        return "File name too long";
    case EBADF:
        return "Bad file descriptor";
    case EINVAL:
        return "Invalid argument";
    default:
        return "Error";
    }
}

static void report(const char* app, const char* path, int err)
{
    write_str(2, app);
    write_str(2, ": ");
    if (path)
    {
        write_str(2, path);
        write_str(2, ": ");
    }
    write_str(2, err_text(err));
    write_str(2, "\n");
}

static int copy_fd(int in, int out)
{
    char buf[IO_BUFFER];
    for (;;)
    {
        int r = read(in, buf, sizeof(buf));
        if (r < 0)
        {
            if (r == -EINTR)
                continue;
            return r;
        }
        if (r == 0)
            return 0;
        int w = write_all(out, buf, (unsigned int)r);
        if (w < 0)
            return w;
    }
}

static int parse_count(const char* s, int* out)
{
    if (!s || !*s)
        return -1;
    int v = 0;
    for (; *s; s++)
    {
        if (*s < '0' || *s > '9')
            return -1;
        if (v > 1000000)
            return -1;
        v = v * 10 + (*s - '0');
    }
    *out = v;
    return 0;
}

/* ---- applets ------------------------------------------------------------ */

static int applet_true(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    return 0;
}

static int applet_false(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    return 1;
}

static int applet_echo(int argc, char** argv)
{
    for (int i = 1; i < argc; i++)
    {
        if (i > 1)
            write_str(1, " ");
        write_str(1, argv[i]);
    }
    write_str(1, "\n");
    return 0;
}

static int applet_cat(int argc, char** argv)
{
    int status = 0;
    if (argc < 2)
        return copy_fd(0, 1) < 0 ? 1 : 0;

    for (int i = 1; i < argc; i++)
    {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0)
        {
            report("cat", argv[i], -fd);
            status = 1;
            continue;
        }
        int r = copy_fd(fd, 1);
        close(fd);
        if (r < 0)
        {
            report("cat", argv[i], -r);
            status = 1;
        }
    }
    return status;
}

struct wc_counts
{
    unsigned int lines;
    unsigned int words;
    unsigned int bytes;
};

static int wc_fd(int fd, struct wc_counts* counts)
{
    char buf[IO_BUFFER];
    int in_word = 0;
    for (;;)
    {
        int r = read(fd, buf, sizeof(buf));
        if (r < 0)
        {
            if (r == -EINTR)
                continue;
            return r;
        }
        if (r == 0)
            return 0;
        for (int i = 0; i < r; i++)
        {
            unsigned char c = (unsigned char)buf[i];
            counts->bytes++;
            if (c == '\n')
                counts->lines++;
            int space = c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                        c == '\v' || c == '\f';
            if (space)
                in_word = 0;
            else if (!in_word)
            {
                in_word = 1;
                counts->words++;
            }
        }
    }
}

static int applet_wc(int argc, char** argv)
{
    int status = 0;
    if (argc < 2)
    {
        struct wc_counts counts = { 0, 0, 0 };
        int r = wc_fd(0, &counts);
        if (r < 0)
        {
            report("wc", NULL, -r);
            return 1;
        }
        printf("%u %u %u\n", counts.lines, counts.words, counts.bytes);
        return 0;
    }

    for (int i = 1; i < argc; i++)
    {
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0)
        {
            report("wc", argv[i], -fd);
            status = 1;
            continue;
        }
        struct wc_counts counts = { 0, 0, 0 };
        int r = wc_fd(fd, &counts);
        close(fd);
        if (r < 0)
        {
            report("wc", argv[i], -r);
            status = 1;
            continue;
        }
        printf("%u %u %u %s\n", counts.lines, counts.words, counts.bytes,
               argv[i]);
    }
    return status;
}

/* Copy at most @n lines (0 copies nothing). Only whole lines up to @n are
 * written; bytes read past the last requested line are discarded. */
static int head_fd(int fd, int n)
{
    char buf[IO_BUFFER];
    int lines = 0;
    while (lines < n)
    {
        int r = read(fd, buf, sizeof(buf));
        if (r < 0)
        {
            if (r == -EINTR)
                continue;
            return r;
        }
        if (r == 0)
            return 0;

        int cut = r;
        for (int i = 0; i < r; i++)
        {
            if (buf[i] == '\n' && ++lines == n)
            {
                cut = i + 1;
                break;
            }
        }
        int w = write_all(1, buf, (unsigned int)cut);
        if (w < 0)
            return w;
    }
    return 0;
}

static int applet_head(int argc, char** argv)
{
    int n = DEFAULT_HEAD_LINES;
    int arg = 1;
    if (arg < argc && strcmp(argv[arg], "-n") == 0)
    {
        if (arg + 1 >= argc || parse_count(argv[arg + 1], &n) < 0)
        {
            report("head", NULL, EINVAL);
            return 1;
        }
        arg += 2;
    }
    if (arg + 1 < argc)
    {
        report("head", argv[arg + 1], EINVAL);
        return 1;
    }

    if (arg >= argc)
    {
        int r = head_fd(0, n);
        if (r < 0)
        {
            report("head", NULL, -r);
            return 1;
        }
        return 0;
    }

    int fd = open(argv[arg], O_RDONLY);
    if (fd < 0)
    {
        report("head", argv[arg], -fd);
        return 1;
    }
    int r = head_fd(fd, n);
    close(fd);
    if (r < 0)
    {
        report("head", argv[arg], -r);
        return 1;
    }
    return 0;
}

static int applet_cp(int argc, char** argv)
{
    if (argc != 3)
    {
        report("cp", NULL, EINVAL);
        return 1;
    }
    const char* src = argv[1];
    const char* dst = argv[2];

    struct stat ss;
    int r = stat(src, &ss);
    if (r < 0)
    {
        report("cp", src, -r);
        return 1;
    }
    /* O_TRUNC would empty the source if both names are the same file. */
    struct stat ds;
    if (stat(dst, &ds) == 0 && ds.st_ino == ss.st_ino && ds.st_dev == ss.st_dev)
    {
        report("cp", dst, EINVAL);
        return 1;
    }

    int in = open(src, O_RDONLY);
    if (in < 0)
    {
        report("cp", src, -in);
        return 1;
    }
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC);
    if (out < 0)
    {
        report("cp", dst, -out);
        close(in);
        return 1;
    }

    r = copy_fd(in, out);
    close(in);
    close(out);
    if (r < 0)
    {
        report("cp", src, -r);
        return 1;
    }
    return 0;
}

static int applet_mkdir(int argc, char** argv)
{
    if (argc < 2)
    {
        report("mkdir", NULL, EINVAL);
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; i++)
    {
        int r = mkdir(argv[i], 0755);
        if (r < 0)
        {
            report("mkdir", argv[i], -r);
            status = 1;
        }
    }
    return status;
}

static int applet_rm(int argc, char** argv)
{
    if (argc < 2)
    {
        report("rm", NULL, EINVAL);
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; i++)
    {
        int r = unlink(argv[i]);
        if (r < 0)
        {
            report("rm", argv[i], -r);
            status = 1;
        }
    }
    return status;
}

static int applet_touch(int argc, char** argv)
{
    if (argc < 2)
    {
        report("touch", NULL, EINVAL);
        return 1;
    }
    int status = 0;
    for (int i = 1; i < argc; i++)
    {
        /* O_CREAT without O_TRUNC: an existing file keeps its contents. There
         * is no utime syscall, so only the existence is updated. */
        int fd = open(argv[i], O_WRONLY | O_CREAT);
        if (fd < 0)
        {
            report("touch", argv[i], -fd);
            status = 1;
            continue;
        }
        close(fd);
    }
    return status;
}

static int applet_sleep(int argc, char** argv)
{
    if (argc != 2 || !*argv[1])
    {
        report("sleep", NULL, EINVAL);
        return 1;
    }
    unsigned int seconds = 0;
    for (const char* p = argv[1]; *p; p++)
    {
        if (*p < '0' || *p > '9' || seconds > MAX_SLEEP_SECONDS)
        {
            report("sleep", argv[1], EINVAL);
            return 1;
        }
        seconds = seconds * 10 + (unsigned int)(*p - '0');
    }
    if (seconds > MAX_SLEEP_SECONDS)
    {
        report("sleep", argv[1], EINVAL);
        return 1;
    }

    struct timespec req = { (int)seconds, 0 };
    struct timespec rem;
    while (nanosleep(&req, &rem) == -EINTR)
    {
        req = rem;
        if (req.tv_sec == 0 && req.tv_nsec == 0)
            break;
    }
    return 0;
}

struct applet
{
    const char* name;
    int (*fn)(int argc, char** argv);
};

static const struct applet s_applets[] = {
    { "cat", applet_cat },     { "cp", applet_cp },
    { "echo", applet_echo },   { "false", applet_false },
    { "head", applet_head },   { "mkdir", applet_mkdir },
    { "rm", applet_rm },       { "sleep", applet_sleep },
    { "touch", applet_touch }, { "true", applet_true },
    { "wc", applet_wc },
};

static int applet_help(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    write_str(2, "usage: utils <applet> [args]\napplets:");
    for (unsigned int i = 0; i < sizeof(s_applets) / sizeof(s_applets[0]); i++)
    {
        write_str(2, " ");
        write_str(2, s_applets[i].name);
    }
    write_str(2, "\n");
    return 1;
}

int main(int argc, char** argv)
{
    if (argc < 1 || !argv || !argv[0])
        return 127;

    /* argv[0] may carry a path when the binary is exec'd directly. */
    const char* name = argv[0];
    const char* slash = strrchr(name, '/');
    if (slash)
        name = slash + 1;

    if (strcmp(name, "utils") == 0)
    {
        if (argc < 2)
            return applet_help(argc, argv);
        argv++;
        argc--;
        name = argv[0];
        slash = strrchr(name, '/');
        if (slash)
            name = slash + 1;
    }

    for (unsigned int i = 0; i < sizeof(s_applets) / sizeof(s_applets[0]); i++)
    {
        if (strcmp(name, s_applets[i].name) == 0)
            return s_applets[i].fn(argc, argv);
    }

    write_str(2, "utils: ");
    write_str(2, name);
    write_str(2, ": unknown applet\n");
    return 127;
}
