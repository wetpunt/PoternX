/* Small static Linux-ABI program: demonstrates time, uname and userfs. */
typedef unsigned long long u64;
typedef long long i64;

typedef struct {
    i64 tv_sec;
    i64 tv_nsec;
} timespec_t;

typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
} utsname_t;

typedef struct {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
} winsize_t;

#define SYS_READ        0
#define SYS_WRITE       1
#define SYS_OPEN        2
#define SYS_CLOSE       3
#define SYS_NANOSLEEP   35
#define SYS_GETPID      39
#define SYS_IOCTL       16
#define SYS_EXIT        60
#define SYS_UNAME       122
#define SYS_CLOCK_GETTIME 228
#define SYS_GETRANDOM   318
#define TIOCGWINSZ      0x5413u

static i64 sys1(i64 n, u64 a)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a)
                     : "rcx", "r11", "memory");
    return ret;
}

static i64 sys2(i64 n, u64 a, u64 b)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b)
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
    puts_local("PoternX userland info\n");

    timespec_t ts;
    if (sys3(SYS_CLOCK_GETTIME, 1, (u64)&ts, 0) == 0) {
        puts_local("uptime: ");
        putu64((u64)ts.tv_sec);
        puts_local(".");
        putu64((u64)(ts.tv_nsec / 1000000));
        puts_local(" s\n");
    } else {
        puts_local("clock_gettime: unsupported\n");
    }

    utsname_t u;
    for (u64 i = 0; i < sizeof(u); i++) {
        ((char *)&u)[i] = 0;
    }
    if (sys2(SYS_UNAME, (u64)&u, 0) == 0) {
        puts_local("uname: ");
        puts_local(u.sysname);
        puts_local(" ");
        puts_local(u.release);
        puts_local("\n");
    } else {
        puts_local("uname: unsupported\n");
    }

    int fd = (int)sys3(SYS_OPEN, (u64)"/sysinfo.txt", 0, 0);
    if (fd >= 0) {
        char buf[256];
        i64 n = sys3(SYS_READ, (u64)fd, (u64)buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = 0;
            puts_local(buf);
        }
        sys2(SYS_CLOSE, (u64)fd, 0);
    } else {
        puts_local("open /sysinfo.txt failed\n");
    }

    puts_local("pid: ");
    putu64((u64)sys1(SYS_GETPID, 0));
    puts_local("\n");

    unsigned char rnd[8];
    if (sys3(SYS_GETRANDOM, (u64)rnd, sizeof(rnd), 0) == (i64)sizeof(rnd)) {
        u64 value = 0;
        for (u64 i = 0; i < sizeof(rnd); i++) {
            value |= (u64)rnd[i] << (i * 8);
        }
        puts_local("random: ");
        putu64(value);
        puts_local("\n");
    } else {
        puts_local("random: unsupported\n");
    }

    winsize_t ws;
    for (u64 i = 0; i < sizeof(ws); i++) {
        ((char *)&ws)[i] = 0;
    }
    if (sys3(SYS_IOCTL, 1, TIOCGWINSZ, (u64)&ws) == 0) {
        puts_local("winsize: ");
        putu64(ws.ws_row);
        puts_local("x");
        putu64(ws.ws_col);
        puts_local("\n");
    } else {
        puts_local("winsize: unsupported\n");
    }

    sys1(SYS_EXIT, 0);
    for (;;) {
        __asm__ volatile("hlt");
    }
}
