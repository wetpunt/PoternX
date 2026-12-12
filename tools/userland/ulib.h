#pragma once

typedef unsigned long long u64;
typedef unsigned int       u32;
typedef unsigned short     u16;
typedef unsigned char      u8;
typedef long long          i64;

#define SYS_READ       0
#define SYS_WRITE      1
#define SYS_OPEN       2
#define SYS_CLOSE      3
#define SYS_STAT       4
#define SYS_FSTAT      5
#define SYS_POLL       7
#define SYS_LSEEK      8
#define SYS_MMAP       9
#define SYS_MPROTECT   10
#define SYS_MUNMAP     11
#define SYS_IOCTL      16
#define SYS_ACCESS     21
#define SYS_PIPE       22
#define SYS_SELECT     23
#define SYS_DUP        32
#define SYS_DUP2       33
#define SYS_NANOSLEEP  35
#define SYS_GETPID     39
#define SYS_FORK       57
#define SYS_EXECVE     59
#define SYS_SHUTDOWN   48
#define SYS_GETSOCKNAME 51
#define SYS_GETPEERNAME 52
#define SYS_FSYNC      74
#define SYS_GETCWD     79
#define SYS_GETRANDOM 318
#define SYS_CHDIR      80
#define SYS_MKDIR      83
#define SYS_RMDIR      84
#define SYS_UNLINK     87
#define SYS_RENAME     82
#define SYS_WAIT4      61
#define SYS_EXIT       60
#define SYS_GETUID     102
#define SYS_GETGID     104
#define SYS_GETEUID    107
#define SYS_GETEGID    108
#define SYS_GETPPID    110
#define SYS_GETDENTS64 217
#define SYS_SOCKET     41
#define SYS_CONNECT    42
#define SYS_SENDTO     133
#define SYS_RECVFROM   144
#define SYS_ARCH_PRCTL 158
#define SYS_GETTID     186
#define SYS_SET_TID_ADDRESS 218
#define SYS_SET_ROBUST_LIST 273
#define SYS_RSEQ       334
#define SYS_READV      19
#define SYS_WRITEV     20
#define SYS_PREAD64    17
#define SYS_PWRITE64   18
#define SYS_FCNTL      72
#define SYS_PIPE2      293
#define SYS_BIND       49
#define SYS_LISTEN     50
#define SYS_ACCEPT     43
#define SYS_ACCEPT4    288
#define SYS_SETSOCKOPT 54
#define SYS_GETSOCKOPT 55
#define SYS_RT_SIGACTION 13
#define SYS_RT_SIGPROCMASK 14
#define SYS_RT_SIGRETURN 15
#define SYS_KILL         62
#define SYS_TGKILL       234

#define O_RDONLY    0
#define O_WRONLY    1
#define O_RDWR      2
#define O_CREAT     0x40
#define O_TRUNC     0x200
#define O_APPEND    0x400
#define O_DIRECTORY 0x10000
#define O_NONBLOCK  0x800
#define O_CLOEXEC   0x80000

#define F_DUPFD          0
#define F_GETFD          1
#define F_SETFD          2
#define F_GETFL          3
#define F_SETFL          4
#define F_DUPFD_CLOEXEC  1030
#define FD_CLOEXEC       1

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define AF_INET   2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC  0x80000

#define SOL_SOCKET 1
#define IPPROTO_TCP_U 6
#define SO_REUSEADDR_U 2
#define SO_TYPE_U 3
#define SO_ERROR_U 4
#define SO_RCVBUF_U 8
#define SO_RCVTIMEO_U 20
#define SO_SNDTIMEO_U 21
#define TCP_NODELAY_U 1
#define MSG_DONTWAIT_U 0x40

#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2
#define TIOCGWINSZ 0x5413u

#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4

#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20

#define MAP_FAILED ((void *)-1)

#define POLLIN   0x0001
#define POLLOUT  0x0004
#define POLLERR  0x0008
#define POLLHUP  0x0010
#define POLLNVAL 0x0020

#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003

typedef struct {
    u16 sin_family;
    u16 sin_port;
    u8  sin_addr[4];
    u8  sin_zero[8];
} user_sockaddr_in_t;

typedef struct {
    int fd;
    u16 events;
    u16 revents;
} user_pollfd_t;

typedef struct {
    i64 tv_sec;
    i64 tv_usec;
} user_timeval_t;

typedef struct {
    u8 bits[128];
} user_fd_set_t;

typedef struct {
    u16 ws_row;
    u16 ws_col;
    u16 ws_xpixel;
    u16 ws_ypixel;
} user_winsize_t;

typedef struct {
    void *iov_base;
    u64   iov_len;
} user_iovec_t;

typedef struct {
    u64 d_ino;
    i64 d_off;
    u16 d_reclen;
    unsigned char d_type;
    char d_name[256];
} __attribute__((packed)) linux_dirent64_t;

typedef struct {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    unsigned st_mode;
    unsigned st_uid;
    unsigned st_gid;
    unsigned pad0;
    u64 st_rdev;
    i64 st_size;
    i64 st_blksize;
    i64 st_blocks;
    u64 st_atime;
    u64 st_atime_nsec;
    u64 st_mtime;
    u64 st_mtime_nsec;
    u64 st_ctime;
    u64 st_ctime_nsec;
    i64 reserved[3];
} user_stat_t;

static inline i64 sys1(i64 n, u64 a)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline i64 sys2(i64 n, u64 a, u64 b)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline i64 sys3(i64 n, u64 a, u64 b, u64 c)
{
    i64 ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline i64 sys6(i64 n, u64 a, u64 b, u64 c,
                       u64 a4, u64 a5, u64 a6)
{
    i64 ret;
    register u64 r10 __asm__("r10") = a4;
    register u64 r8  __asm__("r8")  = a5;
    register u64 r9  __asm__("r9")  = a6;
    __asm__ volatile("syscall" : "=a"(ret)
                     : "a"(n), "D"(a), "S"(b), "d"(c),
                       "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}

static inline u64 ulen(const char *s)
{
    u64 n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static inline void uputs(const char *s)
{
    sys3(SYS_WRITE, 1, (u64)s, ulen(s));
}

static inline void uputu64(u64 value)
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

static inline int uopen(const char *path, u64 flags)
{
    return (int)sys3(SYS_OPEN, (u64)path, flags, 0);
}

static inline i64 uread(int fd, void *buf, u64 count)
{
    return sys3(SYS_READ, (u64)fd, (u64)buf, count);
}

static inline i64 uwrite(int fd, const void *buf, u64 count)
{
    return sys3(SYS_WRITE, (u64)fd, (u64)buf, count);
}

static inline int uclose(int fd)
{
    return (int)sys2(SYS_CLOSE, (u64)fd, 0);
}

static inline int ufsync(int fd)
{
    return (int)sys3(SYS_FSYNC, (u64)fd, 0, 0);
}

static inline i64 ugetrandom(void *buf, u64 len)
{
    return sys3(SYS_GETRANDOM, (u64)buf, len, 0);
}

static inline void *ummap(void *addr, u64 len, int prot, int flags,
                          int fd, i64 off)
{
    return (void *)sys6(SYS_MMAP, (u64)addr, len, (u64)prot,
                        (u64)flags, (u64)(i64)fd, (u64)off);
}

static inline int umunmap(void *addr, u64 len)
{
    return (int)sys2(SYS_MUNMAP, (u64)addr, len);
}

static inline int umprotect(void *addr, u64 len, int prot)
{
    return (int)sys3(SYS_MPROTECT, (u64)addr, len, (u64)prot);
}

static inline int upoll(user_pollfd_t *fds, u64 nfds, int timeout_ms)
{
    return (int)sys3(SYS_POLL, (u64)fds, nfds, (u64)(i64)timeout_ms);
}

static inline int uselect(int nfds, user_fd_set_t *rd, user_fd_set_t *wr,
                          user_fd_set_t *ex, user_timeval_t *tv)
{
    return (int)sys6(SYS_SELECT, (u64)nfds, (u64)rd, (u64)wr,
                     (u64)ex, (u64)tv, 0);
}

static inline int udup(int oldfd)
{
    return (int)sys1(SYS_DUP, (u64)oldfd);
}

static inline int udup2(int oldfd, int newfd)
{
    return (int)sys2(SYS_DUP2, (u64)oldfd, (u64)newfd);
}

static inline unsigned ugetuid(void)  { return (unsigned)sys1(SYS_GETUID, 0); }
static inline unsigned ugetgid(void)  { return (unsigned)sys1(SYS_GETGID, 0); }
static inline unsigned ugeteuid(void) { return (unsigned)sys1(SYS_GETEUID, 0); }
static inline unsigned ugetegid(void) { return (unsigned)sys1(SYS_GETEGID, 0); }
static inline int ugetppid(void)      { return (int)sys1(SYS_GETPPID, 0); }
static inline int ugettid(void)       { return (int)sys1(SYS_GETTID, 0); }

static inline int uarch_prctl(int code, u64 addr)
{
    return (int)sys2(SYS_ARCH_PRCTL, (u64)code, addr);
}

static inline i64 uset_tid_address(void *ptr)
{
    return sys1(SYS_SET_TID_ADDRESS, (u64)ptr);
}

static inline i64 uset_robust_list(void *head, u64 len)
{
    return sys2(SYS_SET_ROBUST_LIST, (u64)head, len);
}

static inline i64 urseq(void *rseq, u32 len, u32 flags)
{
    return sys3(SYS_RSEQ, (u64)rseq, len, flags);
}

static inline i64 ulseek(int fd, i64 offset, u64 whence)
{
    return sys3(SYS_LSEEK, (u64)fd, (u64)offset, whence);
}

static inline i64 ustat(const char *path, user_stat_t *st)
{
    return sys2(SYS_STAT, (u64)path, (u64)st);
}

static inline i64 ufstat(int fd, user_stat_t *st)
{
    return sys2(SYS_FSTAT, (u64)fd, (u64)st);
}

static inline i64 uunlink(const char *path)
{
    return sys2(SYS_UNLINK, (u64)path, 0);
}

static inline i64 urename(const char *oldp, const char *newp)
{
    return sys2(SYS_RENAME, (u64)oldp, (u64)newp);
}

static inline i64 uaccess(const char *path)
{
    return sys2(SYS_ACCESS, (u64)path, 0);
}

static inline i64 ugetcwd(char *buf, u64 size)
{
    return sys2(SYS_GETCWD, (u64)buf, size);
}

static inline i64 uchdir(const char *path)
{
    return sys1(SYS_CHDIR, (u64)path);
}

static inline i64 umkdir(const char *path)
{
    return sys2(SYS_MKDIR, (u64)path, 0);
}

static inline i64 urmdir(const char *path)
{
    return sys1(SYS_RMDIR, (u64)path);
}

static inline int usocket(int domain, int type, int protocol)
{
    return (int)sys3(SYS_SOCKET, (u64)domain, (u64)type, (u64)protocol);
}

static inline i64 uconnect(int fd, const user_sockaddr_in_t *addr)
{
    return sys3(SYS_CONNECT, (u64)fd, (u64)addr, sizeof(*addr));
}

static inline i64 usendto(int fd, const void *buf, u64 len,
                          const user_sockaddr_in_t *addr)
{
    return sys6(SYS_SENDTO, (u64)fd, (u64)buf, len, 0,
                (u64)addr, addr ? sizeof(*addr) : 0);
}

static inline i64 urecvfrom(int fd, void *buf, u64 len,
                            user_sockaddr_in_t *addr, u32 *addrlen)
{
    return sys6(SYS_RECVFROM, (u64)fd, (u64)buf, len, 0,
                (u64)addr, (u64)addrlen);
}

static inline i64 usend(int fd, const void *buf, u64 len)
{
    return usendto(fd, buf, len, 0);
}

static inline i64 urecv(int fd, void *buf, u64 len)
{
    return urecvfrom(fd, buf, len, 0, 0);
}

static inline i64 ubind(int fd, const user_sockaddr_in_t *addr)
{
    return sys3(SYS_BIND, (u64)fd, (u64)addr, sizeof(*addr));
}

static inline i64 ulisten(int fd, int backlog)
{
    return sys2(SYS_LISTEN, (u64)fd, (u64)backlog);
}

static inline int uaccept(int fd, user_sockaddr_in_t *addr, u32 *len)
{
    return (int)sys3(SYS_ACCEPT, (u64)fd, (u64)addr, (u64)len);
}

static inline int uaccept4(int fd, user_sockaddr_in_t *addr, u32 *len,
                           int flags)
{
    return (int)sys6(SYS_ACCEPT4, (u64)fd, (u64)addr, (u64)len,
                     (u64)flags, 0, 0);
}

static inline i64 usetsockopt(int fd, int level, int optname,
                              const void *val, u32 len)
{
    return sys6(SYS_SETSOCKOPT, (u64)fd, (u64)level, (u64)optname,
                (u64)val, len, 0);
}

static inline i64 ugetsockopt(int fd, int level, int optname,
                              void *val, u32 *len)
{
    return sys6(SYS_GETSOCKOPT, (u64)fd, (u64)level, (u64)optname,
                (u64)val, (u64)len, 0);
}

static inline i64 urecv_flags(int fd, void *buf, u64 len, int flags)
{
    return sys6(SYS_RECVFROM, (u64)fd, (u64)buf, len, (u64)flags, 0, 0);
}

static inline int ushutdown(int fd, int how)
{
    return (int)sys2(SYS_SHUTDOWN, (u64)fd, (u64)how);
}

static inline int ugetsockname(int fd, user_sockaddr_in_t *addr, u32 *len)
{
    return (int)sys3(SYS_GETSOCKNAME, (u64)fd, (u64)addr, (u64)len);
}

static inline int ugetpeername(int fd, user_sockaddr_in_t *addr, u32 *len)
{
    return (int)sys3(SYS_GETPEERNAME, (u64)fd, (u64)addr, (u64)len);
}

static inline int uioctl(int fd, u64 req, void *arg)
{
    return (int)sys3(SYS_IOCTL, (u64)fd, req, (u64)arg);
}

/* --- minimal signals (batch 8) --- */
#define SIG_DFL  ((void *)0)
#define SIG_IGN  ((void *)1)
#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SA_RESETHAND_U 0x80000000ULL

typedef struct {
    void *handler;
    u64 flags;
    void *restorer;
    u64 mask;
} user_sigaction_t;

/* Trampoline every caught handler returns into: at that point RSP points
 * at the saved ucontext, which rt_sigreturn expects in RDI. Keep this
 * exact shape; the kernel builds its signal frame around it. */
__attribute__((naked)) static void usig_restorer(void)
{
    __asm__ volatile(
        "mov %rsp, %rdi\n\t"
        "mov $15, %rax\n\t"           /* SYS_RT_SIGRETURN */
        "syscall\n\t"
        "ud2\n\t");
}

static inline i64 usigaction(int signo, user_sigaction_t *act,
                             user_sigaction_t *old)
{
    if (act && act->handler != SIG_DFL && act->handler != SIG_IGN &&
        !act->restorer) {
        act->restorer = (void *)usig_restorer;
    }
    return sys6(SYS_RT_SIGACTION, (u64)signo, (u64)act, (u64)old, 8, 0, 0);
}

static inline i64 usigprocmask(int how, u64 setmask, u64 *oldmask)
{
    return sys6(SYS_RT_SIGPROCMASK, (u64)how, (u64)&setmask, (u64)oldmask,
                8, 0, 0);
}

static inline i64 ukill(i64 pid, int signo)
{
    return sys2(SYS_KILL, (u64)pid, (u64)signo);
}

static inline i64 ufork(void)
{
    return sys1(SYS_FORK, 0);
}

static inline i64 ugetpid(void)
{
    return sys1(SYS_GETPID, 0);
}

static inline i64 upipe(int fds[2])
{
    return sys1(SYS_PIPE, (u64)fds);
}

static inline i64 upipe2(int fds[2], int flags)
{
    return sys2(SYS_PIPE2, (u64)fds, (u64)flags);
}

static inline i64 ufcntl(int fd, int cmd, u64 arg)
{
    return sys3(SYS_FCNTL, (u64)fd, (u64)cmd, arg);
}

static inline i64 ureadv(int fd, user_iovec_t *iov, u64 iovcnt)
{
    return sys3(SYS_READV, (u64)fd, (u64)iov, iovcnt);
}

static inline i64 uwritev(int fd, user_iovec_t *iov, u64 iovcnt)
{
    return sys3(SYS_WRITEV, (u64)fd, (u64)iov, iovcnt);
}

static inline i64 upread(int fd, void *buf, u64 count, i64 pos)
{
    return sys6(SYS_PREAD64, (u64)fd, (u64)buf, count, (u64)pos, 0, 0);
}

static inline i64 upwrite(int fd, const void *buf, u64 count, i64 pos)
{
    return sys6(SYS_PWRITE64, (u64)fd, (u64)buf, count, (u64)pos, 0, 0);
}

static inline i64 uexecve(const char *path)
{
    return sys3(SYS_EXECVE, (u64)path, 0, 0);
}

static inline i64 uwait4(i64 pid, int *status)
{
    return sys3(SYS_WAIT4, (u64)pid, (u64)status, 0);
}

static inline void uexit(int code)
{
    sys1(SYS_EXIT, (u64)code);
    for (;;) {
        __asm__ volatile("hlt");
    }
}
