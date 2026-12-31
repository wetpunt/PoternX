/* Fallback pxal image used only when the build host has no Rust + musl
 * toolchain.  The real pxal is built from tools/pxal with cargo. */
typedef unsigned long long u64;

static long sys_write(u64 fd, const char *buf, u64 len)
{
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(1ULL), "D"(fd), "S"(buf), "d"(len)
                     : "rcx", "r11", "memory");
    return ret;
}

static void sys_exit(long code)
{
    __asm__ volatile("syscall"
                     :
                     : "a"(60ULL), "D"((u64)code)
                     : "rcx", "r11", "memory");
    for (;;) {}
}

static const char msg[] =
    "pxal: built without the Rust musl target; install rustup target "
    "x86_64-unknown-linux-musl and rebuild to enable app installation\n";

void _start(void)
{
    sys_write(1, msg, sizeof(msg) - 1);
    sys_exit(1);
}
