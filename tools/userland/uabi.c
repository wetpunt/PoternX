/* Static Linux-ABI program: exercises the batch-3/4 syscall surface. */
#include "ulib.h"

static void puthex(u64 value)
{
    static const char digits[] = "0123456789abcdef";
    char buf[16];
    int n = 0;

    do {
        buf[n++] = digits[value & 0xF];
        value >>= 4;
    } while (value);
    uputs("0x");
    while (n > 0) sys3(SYS_WRITE, 1, (u64)&buf[--n], 1);
}

static void fail(const char *what)
{
    uputs("abi4 fail: ");
    uputs(what);
    uputs("\n");
    uexit(1);
    for (;;) __asm__ volatile("hlt");
}

static volatile int sig_count;
static volatile int sig_last;

static void sig_handler8(int signo, void *info, void *ctx)
{
    (void)info;
    (void)ctx;
    sig_count++;
    sig_last = signo;
}

static int bytes_are(const u8 *p, const char *want, u64 n)
{
    for (u64 i = 0; i < n; i++) {
        if (p[i] != (u8)want[i]) return 0;
    }
    return 1;
}

void _start(void)
{
    uputs("PoternX ABI batch 4\n");

    u8 *p1 = (u8 *)ummap(0, 4096, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p1 == MAP_FAILED || !p1) fail("mmap");
    int zero = 1;
    for (u64 i = 0; i < 4096; i++) if (p1[i] != 0) { zero = 0; break; }
    if (!zero) fail("mmap zero");
    uputs("mmap: zero ok at ");
    puthex((u64)p1);
    uputs("\n");

    for (u64 i = 0; i < 4096; i++) p1[i] = (u8)(i * 7u);
    for (u64 i = 0; i < 4096; i++) {
        if (p1[i] != (u8)(i * 7u)) fail("mmap store");
    }

    u8 *p2 = (u8 *)ummap(0, 4096, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p2 == MAP_FAILED || !p2 || p2 == p1) fail("mmap second");
    if (umprotect(p2, 4096, PROT_READ) != 0) fail("mprotect");
    if (umunmap(p2, 4096) != 0) fail("munmap");
    uputs("mmap: second page distinct, mprotect/munmap ok\n");

    int fd = uopen("/abi3.txt", O_CREAT | O_RDWR | O_TRUNC);
    if (fd < 0) fail("open");
    if (uwrite(fd, "abc", 3) != 3) fail("write");
    if (udup2(fd, 7) != 7) fail("dup2");
    if (uwrite(7, "def", 3) != 3) fail("dup2 write");
    int dupfd = udup(fd);
    if (dupfd < 3 || dupfd == fd || dupfd == 7) fail("dup");

    u8 buf[32];
    if (ulseek(fd, 0, SEEK_SET) != 0) fail("lseek");
    i64 n = uread(fd, buf, 6);
    if (n != 6 || !bytes_are(buf, "abcdef", 6)) fail("shared offset");
    uputs("dup2: shared offset ok\n");

    uclose(dupfd);
    uclose(7);
    uclose(fd);
    uunlink("/abi3.txt");

    if (ugetuid() != 0 || ugeteuid() != 0 ||
        ugetgid() != 0 || ugetegid() != 0) fail("uid");
    if (ugettid() != 1 || ugetppid() != 0) fail("tid");
    uputs("uid: 0/0 gid: 0/0 tid: 1\n");

    u64 fs = 0;
    if (uarch_prctl(ARCH_SET_FS, 0x2000000ULL) != 0) fail("arch set");
    if (uarch_prctl(ARCH_GET_FS, (u64)&fs) != 0 ||
        fs != 0x2000000ULL) fail("arch get");
    uputs("arch_prctl: fs ok\n");

    static int clear_tid;
    if (uset_tid_address(&clear_tid) != 1) fail("set_tid_address");
    if (uset_robust_list(0, 0) != 0) fail("set_robust_list");
    if (urseq(0, 0, 0) != 0) fail("rseq");

    user_pollfd_t pf;
    pf.fd = 1;
    pf.events = POLLOUT;
    pf.revents = 0;
    if (upoll(&pf, 1, 0) != 1 || !(pf.revents & POLLOUT)) fail("poll stdout");
    pf.fd = -1;
    pf.events = POLLIN;
    pf.revents = 0;
    if (upoll(&pf, 1, 0) != 0 || pf.revents != 0) fail("poll empty");
    uputs("poll: ready\n");

    fd = uopen("/sysinfo.txt", O_RDONLY);
    if (fd < 0) fail("poll open");
    pf.fd = fd;
    pf.events = POLLIN;
    pf.revents = 0;
    if (upoll(&pf, 1, 0) != 1 || !(pf.revents & POLLIN)) fail("poll file");
    uclose(fd);

    user_fd_set_t wr, rd;
    user_timeval_t tv;
    for (u64 i = 0; i < sizeof(wr.bits); i++) wr.bits[i] = 0;
    for (u64 i = 0; i < sizeof(rd.bits); i++) rd.bits[i] = 0;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    wr.bits[1 >> 3] |= (u8)(1u << (1 & 7));
    if (uselect(2, 0, &wr, 0, &tv) != 1 ||
        !(wr.bits[1 >> 3] & (1u << (1 & 7)))) fail("select stdout");

    fd = uopen("/sysinfo.txt", O_RDONLY);
    if (fd < 0) fail("select open");
    for (u64 i = 0; i < sizeof(rd.bits); i++) rd.bits[i] = 0;
    rd.bits[fd >> 3] |= (u8)(1u << (fd & 7));
    if (uselect(fd + 1, &rd, 0, 0, &tv) != 1 ||
        !(rd.bits[fd >> 3] & (1u << (fd & 7)))) fail("select file");
    uclose(fd);
    uputs("select: ready\n");

    /* --- ABI batch 4: fcntl/cloexec, readv/writev, pread/pwrite --- */
    fd = uopen("/abi4.txt", O_CREAT | O_RDWR | O_TRUNC);
    if (fd < 0) fail("abi4 open");
    if (ufcntl(fd, F_GETFD, 0) != 0) fail("fcntl getfd");
    if (ufcntl(fd, F_SETFD, FD_CLOEXEC) != 0 ||
        ufcntl(fd, F_GETFD, 0) != FD_CLOEXEC) fail("fcntl setfd");
    if (ufcntl(fd, F_SETFD, 0) != 0 ||
        ufcntl(fd, F_GETFD, 0) != 0) fail("fcntl unsetfd");
    if ((ufcntl(fd, F_GETFL, 0) & 3) != O_RDWR) fail("fcntl getfl");
    int hi = (int)ufcntl(fd, F_DUPFD, 5);
    if (hi < 5) fail("fcntl dupfd");
    int hi2 = (int)ufcntl(fd, F_DUPFD_CLOEXEC, 6);
    if (hi2 < 6 || ufcntl(hi2, F_GETFD, 0) != FD_CLOEXEC) {
        fail("fcntl dupfd cloexec");
    }
    uputs("fcntl: ok\n");

    int cfd = uopen("/abi4.txt", O_RDONLY | O_CLOEXEC);
    if (cfd < 0 || ufcntl(cfd, F_GETFD, 0) != FD_CLOEXEC) fail("open cloexec");
    uclose(cfd);
    uputs("fcntl: O_CLOEXEC ok\n");

    user_iovec_t wv[2];
    wv[0].iov_base = (void *)"ab";
    wv[0].iov_len = 2;
    wv[1].iov_base = (void *)"cde";
    wv[1].iov_len = 3;
    if (uwritev(fd, wv, 2) != 5) fail("writev");
    if (ulseek(fd, 0, SEEK_SET) != 0) fail("abi4 lseek");

    char b1[4], b2[4];
    user_iovec_t rv[2];
    rv[0].iov_base = b1;
    rv[0].iov_len = 2;
    rv[1].iov_base = b2;
    rv[1].iov_len = 3;
    if (ureadv(fd, rv, 2) != 5) fail("readv");
    if (!bytes_are((const u8 *)b1, "ab", 2) ||
        !bytes_are((const u8 *)b2, "cde", 3)) fail("readv data");
    uputs("readv/writev: ok\n");

    /* pread/pwrite work at an absolute offset and keep the fd offset. */
    if (upwrite(fd, "XY", 2, 1) != 2) fail("pwrite");
    char pb[8];
    if (upread(fd, pb, 5, 0) != 5 ||
        !bytes_are((const u8 *)pb, "aXYde", 5)) fail("pread");
    if (ulseek(fd, 0, SEEK_CUR) != 5) fail("pread offset kept");
    uputs("pread/pwrite: ok\n");

    /* F_SETFL O_APPEND: writes land at EOF regardless of the offset. */
    if (ufcntl(fd, F_SETFL, O_APPEND) != 0) fail("setfl append");
    if (ulseek(fd, 0, SEEK_SET) != 0) fail("append lseek");
    if (uwrite(fd, "Z", 1) != 1) fail("append write");
    if (upread(fd, pb, 6, 0) != 6 ||
        !bytes_are((const u8 *)pb, "aXYdeZ", 6)) fail("append data");
    uputs("fcntl: O_APPEND ok\n");

    uclose(hi2);
    uclose(hi);
    uclose(fd);
    uunlink("/abi4.txt");

    /* --- ABI batch 5: bind/listen/accept, sockopt, honest nonblock --- */
    {
        user_sockaddr_in_t ba;
        for (u64 i = 0; i < sizeof(ba); i++) ((u8 *)&ba)[i] = 0;
        ba.sin_family = AF_INET;
        ((u8 *)&ba.sin_port)[0] = 18080 >> 8;
        ((u8 *)&ba.sin_port)[1] = 18080 & 0xff;
        ba.sin_addr[0] = 10; ba.sin_addr[2] = 2; ba.sin_addr[3] = 15;

        int lfd = usocket(AF_INET, SOCK_STREAM, 0);
        if (lfd < 16) fail("batch5 socket");
        if (ubind(lfd, &ba) != 0) fail("bind");
        user_sockaddr_in_t ga;
        u32 glen = sizeof(ga);
        if (ugetsockname(lfd, &ga, &glen) != 0 ||
            (u16)(((u16)((u8 *)&ga.sin_port)[0] << 8) |
                  ((u8 *)&ga.sin_port)[1]) != 18080) fail("bind name");
        if (ubind(lfd, &ba) != -22) fail("bind twice");
        int lfd2 = usocket(AF_INET, SOCK_STREAM, 0);
        if (lfd2 < 16 || ubind(lfd2, &ba) != -98) fail("bind inuse");
        if (uaccept(lfd2, 0, 0) != -22) fail("accept not listening");
        uclose(lfd2);

        int ufd = usocket(AF_INET, SOCK_DGRAM, 0);
        if (ufd < 16 || ulisten(ufd, 5) != -95) fail("listen udp");
        ((u8 *)&ba.sin_port)[0] = 19280 >> 8;
        ((u8 *)&ba.sin_port)[1] = 19280 & 0xff;
        if (ubind(ufd, &ba) != 0) fail("bind udp");
        if (ufcntl(ufd, F_SETFL, O_NONBLOCK) != 0) fail("udp setfl");
        char ub[8];
        if (urecv(ufd, ub, sizeof(ub)) != -11) fail("udp nonblock recv");
        if (ufcntl(ufd, F_SETFL, 0) != 0) fail("udp setfl clear");
        if (urecv_flags(ufd, ub, sizeof(ub), MSG_DONTWAIT_U) != -11) {
            fail("udp MSG_DONTWAIT");
        }
        uclose(ufd);
        uputs("bind: udp + nonblock recv ok\n");

        if (ulisten(lfd, 5) != 0) fail("listen");
        user_pollfd_t lp;
        lp.fd = lfd; lp.events = POLLIN; lp.revents = 0;
        if (upoll(&lp, 1, 0) != 0) fail("poll listen idle");
        if (ufcntl(lfd, F_SETFL, O_NONBLOCK) != 0 ||
            !(ufcntl(lfd, F_GETFL, 0) & O_NONBLOCK)) fail("listen setfl");
        if (uaccept(lfd, 0, 0) != -11) fail("accept nonblock");
        if (ufcntl(lfd, F_SETFL, 0) != 0) fail("listen setfl clear");
        uputs("listen: nonblock accept EAGAIN ok\n");

        int one = 1, v = 0;
        u32 vlen = sizeof(v);
        if (usetsockopt(lfd, SOL_SOCKET, SO_REUSEADDR_U, &one, 4) != 0 ||
            ugetsockopt(lfd, SOL_SOCKET, SO_REUSEADDR_U, &v, &vlen) != 0 ||
            v != 1) fail("sockopt reuseaddr");
        user_timeval_t tvv;
        tvv.tv_sec = 0; tvv.tv_usec = 250000;
        vlen = sizeof(tvv);
        if (usetsockopt(lfd, SOL_SOCKET, SO_RCVTIMEO_U, &tvv, 16) != 0 ||
            ugetsockopt(lfd, SOL_SOCKET, SO_RCVTIMEO_U, &tvv, &vlen) != 0 ||
            vlen != 16 || tvv.tv_sec != 0 || tvv.tv_usec != 250000) {
            fail("sockopt rcvtimeo");
        }
        vlen = sizeof(v);
        if (ugetsockopt(lfd, SOL_SOCKET, SO_TYPE_U, &v, &vlen) != 0 ||
            v != SOCK_STREAM) fail("sockopt type");
        vlen = sizeof(v);
        if (ugetsockopt(lfd, SOL_SOCKET, SO_ERROR_U, &v, &vlen) != 0 ||
            v != 0) fail("sockopt error");
        if (usetsockopt(lfd, IPPROTO_TCP_U, TCP_NODELAY_U, &one, 4) != 0) {
            fail("sockopt nodelay");
        }
        if (ugetsockopt(lfd, 999, SO_TYPE_U, &v, &vlen) != -92) {
            fail("sockopt bad level");
        }
        uputs("sockopt: ok\n");

        int nfd = usocket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
        if (nfd < 16 || !(ufcntl(nfd, F_GETFL, 0) & O_NONBLOCK)) {
            fail("socket nonblock flag");
        }
        char nb2[4];
        if (urecv(nfd, nb2, sizeof(nb2)) != -107) fail("recv notconn");
        uclose(nfd);
        uclose(lfd);
        uputs("nonblock: SOCK_NONBLOCK ok\n");
    }

    /* --- ABI batch 6: file-backed mmap, vector I/O on pipes --- */
    {
        int mfd = uopen("/abimmap.txt", O_CREAT | O_RDWR | O_TRUNC);
        if (mfd < 0) fail("mmap file open");
        if (uwrite(mfd, "hello-map", 9) != 9) fail("mmap file write");

        if ((i64)ummap(0, 4096, PROT_READ, MAP_PRIVATE, mfd, 1) >= 0) {
            fail("mmap unaligned offset");
        }
        char *mp = (char *)ummap(0, 4096, PROT_READ, MAP_PRIVATE, mfd, 0);
        if ((i64)mp < 0) fail("mmap file private");
        if (!bytes_are((const u8 *)mp, "hello-map", 9)) fail("mmap private data");
        if (umunmap(mp, 4096) != 0) fail("munmap private");
        uputs("mmap: file private ok\n");

        char *ms = (char *)ummap(0, 4096, PROT_READ | PROT_WRITE,
                                 MAP_SHARED, mfd, 0);
        if ((i64)ms < 0) fail("mmap file shared");
        ms[0] = 'X';
        ms[5] = 'M';
        if (umunmap(ms, 4096) != 0) fail("munmap shared");
        char fb[16];
        if (upread(mfd, fb, 9, 0) != 9 ||
            !bytes_are((const u8 *)fb, "XelloMmap", 9)) {
            fail("mmap shared flush");
        }
        uclose(mfd);
        uunlink("/abimmap.txt");
        uputs("mmap: file shared flush ok\n");

        int pfds[2];
        if (upipe(pfds) != 0) fail("pipe vector create");
        user_iovec_t pw[2], pr[2];
        pw[0].iov_base = (void *)"ab";
        pw[0].iov_len = 2;
        pw[1].iov_base = (void *)"cde";
        pw[1].iov_len = 3;
        if (uwritev(pfds[1], pw, 2) != 5) fail("pipe writev");
        char pb1[4] = {0, 0, 0, 0}, pb2[4] = {0, 0, 0, 0};
        pr[0].iov_base = pb1;
        pr[0].iov_len = 2;
        pr[1].iov_base = pb2;
        pr[1].iov_len = 3;
        if (ureadv(pfds[0], pr, 2) != 5) fail("pipe readv");
        if (!bytes_are((const u8 *)pb1, "ab", 2) ||
            !bytes_are((const u8 *)pb2, "cde", 3)) fail("pipe vector data");
        uclose(pfds[0]);
        uclose(pfds[1]);
        uputs("pipe: writev/readv ok\n");
    }

    /* --- ABI batch 7: userfs v3 files up to 4 KiB --- */
    {
        int bfd = uopen("/big7.txt", O_CREAT | O_RDWR | O_TRUNC);
        if (bfd < 0) fail("big file open");
        static char big[3000];
        for (u64 i = 0; i < sizeof(big); i++) big[i] = (char)('A' + (i % 26));
        if (uwrite(bfd, big, sizeof(big)) != (i64)sizeof(big)) {
            fail("big file write");
        }
        char spot[8];
        if (upread(bfd, spot, 4, 2996) != 4 ||
            !bytes_are((const u8 *)spot, "GHIJ", 4)) fail("big file tail");
        uclose(bfd);
        uunlink("/big7.txt");
        uputs("userfs: 3 KiB file ok\n");
    }

    /* --- ABI batch 8: minimal signals --- */
    {
        user_sigaction_t sa8;
        sa8.handler = (void *)sig_handler8;
        sa8.flags = 0;
        sa8.restorer = 0;
        sa8.mask = 0;
        if (usigaction(10, &sa8, 0) != 0) fail("sigaction install");
        if (ukill(ugetpid(), 10) != 0) fail("kill self");
        if (sig_count != 1 || sig_last != 10) fail("signal handler run");

        u64 oldm8;
        if (usigprocmask(SIG_BLOCK, 1ULL << (10 - 1), &oldm8) != 0) {
            fail("sigprocmask block");
        }
        if (ukill(ugetpid(), 10) != 0) fail("kill blocked self");
        if (sig_count != 1) fail("blocked signal delivered early");
        if (usigprocmask(SIG_UNBLOCK, 1ULL << (10 - 1), 0) != 0) {
            fail("sigprocmask unblock");
        }
        if (sig_count != 2) fail("unblocked signal not delivered");

        sa8.handler = SIG_IGN;
        if (usigaction(12, &sa8, 0) != 0) fail("sigaction ignore");
        if (ukill(ugetpid(), 12) != 0) fail("kill ignored self");
        if (sig_count != 2) fail("ignored signal ran handler");
        uputs("signals: handler + block ok\n");
    }

    uputs("abi4 ok\n");
    uexit(0);
    for (;;) __asm__ volatile("hlt");
}
