/* Static Linux-ABI program: exercises brk() and user heap memory. */
typedef unsigned long long u64;
typedef long long i64;

#define SYS_WRITE 1
#define SYS_BRK   12
#define SYS_EXIT  60

static i64 sys1(i64 n, u64 a)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a)
                     : "rcx", "r11", "memory");
    return ret;
}

static i64 sys3(i64 n, u64 a, u64 b, u64 c)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return ret;
}

static u64 strlen_local(const char *s)
{
    u64 n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static void puts_local(const char *s)
{
    sys3(SYS_WRITE, 1, (u64)s, strlen_local(s));
}

static void putu64(u64 value)
{
    char buf[24];
    int n = 0;
    if (value == 0) {
        buf[n++] = '0';
    }
    while (value != 0) {
        buf[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        char c = buf[--n];
        sys3(SYS_WRITE, 1, (u64)&c, 1);
    }
}

void _start(void)
{
    puts_local("PoternX userland heap\n");

    i64 start = sys1(SYS_BRK, 0);
    i64 want = start + 4096;
    i64 got = sys1(SYS_BRK, (u64)want);

    puts_local("brk start: ");
    putu64((u64)start);
    puts_local("\nbrk end: ");
    putu64((u64)got);
    puts_local("\n");

    if (got < want) {
        puts_local("brk failed\n");
        sys1(SYS_EXIT, 1);
        for (;;) {
            __asm__ volatile("hlt");
        }
    }

    volatile unsigned char *p = (volatile unsigned char *)(u64)start;
    for (u64 i = 0; i < 4096; i++) {
        p[i] = (unsigned char)(i & 0xFF);
    }

    int ok = 1;
    for (u64 i = 0; i < 4096; i++) {
        if (p[i] != (unsigned char)(i & 0xFF)) {
            ok = 0;
            break;
        }
    }

    puts_local(ok ? "heap ok: 4096 bytes\n" : "heap check failed\n");
    sys1(SYS_EXIT, ok ? 0 : 1);
    for (;;) {
        __asm__ volatile("hlt");
    }
}
