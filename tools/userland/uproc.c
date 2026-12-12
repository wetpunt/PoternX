/* Static Linux-ABI program: exercises fork/exec/wait and pipes. */
#include "ulib.h"

static int g_value = 5;
static volatile int g_sig_seen;
static volatile unsigned long g_spin;

static void proc_sig_handler(int signo, void *info, void *ctx)
{
    (void)info;
    (void)ctx;
    if (signo == 10) g_sig_seen++;
}

static void fail(const char *what)
{
    uputs("proc fail: ");
    uputs(what);
    uputs("\n");
    uexit(1);
}

static int bytes_are(const char *p, const char *want, i64 n)
{
    for (i64 i = 0; i < n; i++) {
        if (p[i] != want[i]) return 0;
    }
    return 1;
}

static int status_code(int st)
{
    return (st >> 8) & 0xff;
}

/* Reads the fd number stored in /cloexec-test, or -1 when absent. */
static int cloexec_marker_fd(void)
{
    int m = uopen("/cloexec-test", O_RDONLY);
    if (m < 0) return -1;
    char buf[16];
    i64 n = uread(m, buf, sizeof(buf) - 1);
    uclose(m);
    if (n <= 0) return -1;
    buf[n] = 0;
    int v = 0, any = 0;
    for (i64 i = 0; i < n; i++) {
        if (buf[i] < '0' || buf[i] > '9') break;
        v = v * 10 + (buf[i] - '0');
        any = 1;
    }
    return any ? v : -1;
}

void _start(void)
{
    /* A child that execve()d this image lands here with a marker file
     * naming a close-on-exec fd: exit 7 when the kernel closed it. */
    int mfd = cloexec_marker_fd();
    if (mfd >= 0 && ugetpid() != 1) {
        uunlink("/cloexec-test");
        uexit(ufcntl(mfd, F_GETFD, 0) == -9 ? 7 : 8);
    }
    if (mfd >= 0) uunlink("/cloexec-test");   /* stale marker: ignore */

    uputs("PoternX process model\n");

    if (ugetpid() != 1) fail("root pid");
    uputs("pid: root 1\n");

    /* pipe: child writes, parent blocks in read then waits. */
    int fds[2];
    if (upipe(fds) != 0) fail("pipe");
    uputs("pipe: created\n");

    i64 pid = ufork();
    if (pid < 0) fail("fork writer");
    if (pid == 0) {
        uclose(fds[0]);
        const char msg[] = "hello through the pipe";
        if (uwrite(fds[1], msg, (u64)(sizeof(msg) - 1)) !=
            (i64)(sizeof(msg) - 1)) {
            uexit(2);
        }
        uclose(fds[1]);
        uexit(42);
    }

    uclose(fds[1]);
    char buf[64];
    i64 n = uread(fds[0], buf, sizeof(buf));
    uclose(fds[0]);
    if (n != 22 || !bytes_are(buf, "hello through the pipe", n)) {
        fail("pipe read");
    }
    uputs("pipe: read from child\n");

    int st = 0;
    i64 got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 42) fail("wait writer");
    uputs("wait: child status 42\n");

    /* pipe the other way: parent writes, child blocks in read. */
    if (upipe(fds) != 0) fail("pipe2");
    pid = ufork();
    if (pid < 0) fail("fork reader");
    if (pid == 0) {
        uclose(fds[1]);
        n = uread(fds[0], buf, sizeof(buf));
        uclose(fds[0]);
        if (n != 11 || !bytes_are(buf, "child reads", n)) uexit(3);
        uexit(7);
    }

    uclose(fds[0]);
    const char msg2[] = "child reads";
    if (uwrite(fds[1], msg2, (u64)(sizeof(msg2) - 1)) !=
        (i64)(sizeof(msg2) - 1)) {
        fail("pipe write");
    }
    uclose(fds[1]);
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 7) fail("wait reader");
    uputs("wait: reader child status 7\n");

    /* fork + exec: the child replaces itself with the hello image. */
    pid = ufork();
    if (pid < 0) fail("fork exec");
    if (pid == 0) {
        uexecve("/hello");
        uexit(4);                       /* only on exec failure */
    }
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 0) fail("wait exec");
    uputs("exec: child ran hello\n");

    /* The user window is shared copy-on-write on fork: the child sees
     * the fork-time value and its own writes stay private, and a parent
     * write after the fork is invisible to the child. */
    pid = ufork();
    if (pid < 0) fail("fork cow");
    if (pid == 0) {
        if (ugetpid() == 1) uexit(5);
        if (g_value != 5) uexit(6);     /* fork-time snapshot */
        g_value = 99;
        uexit(g_value);
    }
    g_value = 77;                       /* parent write after fork */
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 99) fail("cow child");
    if (g_value != 77) fail("cow parent");
    uputs("fork: private address window\n");

    /* Sockets survive fork: the child sees the same local port on the
     * inherited fd, and closing its copy leaves the parent's usable. */
    int sfd = usocket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 16) fail("socket create");
    user_sockaddr_in_t sa;
    u32 slen = sizeof(sa);
    if (ugetsockname(sfd, &sa, &slen) != 0 || sa.sin_port == 0) {
        fail("socket name");
    }
    u16 sport = sa.sin_port;            /* raw bytes: equality is enough */
    pid = ufork();
    if (pid < 0) fail("fork socket");
    if (pid == 0) {
        user_sockaddr_in_t csa;
        u32 clen = sizeof(csa);
        if (ugetsockname(sfd, &csa, &clen) != 0 || csa.sin_port != sport) {
            uexit(9);
        }
        uclose(sfd);                    /* drops only the child's reference */
        uexit(0);
    }
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 0) fail("socket inherit child");
    slen = sizeof(sa);
    if (ugetsockname(sfd, &sa, &slen) != 0 || sa.sin_port != sport) {
        fail("socket survive child close");
    }
    uputs("fork: socket inherited\n");

    /* dup() shares the same socket; closing the original keeps the dup. */
    int dsfd = udup(sfd);
    if (dsfd < 16 || dsfd == sfd) fail("dup socket");
    uclose(sfd);
    slen = sizeof(sa);
    if (ugetsockname(dsfd, &sa, &slen) != 0 || sa.sin_port != sport) {
        fail("dup socket survives");
    }
    uclose(dsfd);
    uputs("dup: socket shared\n");

    /* A failed execve leaves every descriptor untouched. */
    pid = ufork();
    if (pid < 0) fail("fork execfail");
    if (pid == 0) {
        int efd = uopen("/sysinfo.txt", O_RDONLY | O_CLOEXEC);
        if (efd < 0) uexit(10);
        if (uexecve("/nonexistent") >= 0) uexit(10);
        if (ufcntl(efd, F_GETFD, 0) != FD_CLOEXEC) uexit(10);
        uexit(0);
    }
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 0) fail("failed exec keeps fds");
    uputs("exec: failed exec keeps fds\n");

    /* execve("/proc") closes O_CLOEXEC descriptors: the re-exec'd image
     * finds the marker, checks its fd and exits 7 (see _start). */
    int xfd = uopen("/sysinfo.txt", O_RDONLY | O_CLOEXEC);
    if (xfd < 0) fail("cloexec open");
    int mfdw = uopen("/cloexec-test", O_CREAT | O_RDWR | O_TRUNC);
    if (mfdw < 0) fail("cloexec marker open");
    char nb[12], rev[12];
    int nn = 0, rn = 0, v = xfd;
    if (v == 0) rev[rn++] = '0';
    while (v > 0) { rev[rn++] = (char)('0' + (v % 10)); v /= 10; }
    while (rn > 0) nb[nn++] = rev[--rn];
    if (uwrite(mfdw, nb, (u64)nn) != nn) fail("cloexec marker write");
    uclose(mfdw);

    pid = ufork();
    if (pid < 0) fail("fork cloexec");
    if (pid == 0) {
        uexecve("/proc");
        uexit(11);                      /* only on exec failure */
    }
    got = uwait4(pid, &st);
    uclose(xfd);
    if (got != pid || status_code(st) != 7) fail("cloexec closed on exec");
    uputs("exec: cloexec closed on exec\n");

    /* TCP server: child accepts a connection from the host probe on the
     * TAP network (tools/tcp_probe.py, started by check.sh), answers it. */
    {
        int lfd = usocket(AF_INET, SOCK_STREAM, 0);
        if (lfd < 16) fail("server socket");
        user_sockaddr_in_t ba;
        for (u64 i = 0; i < sizeof(ba); i++) ((u8 *)&ba)[i] = 0;
        ba.sin_family = AF_INET;
        ((u8 *)&ba.sin_port)[0] = 18081 >> 8;
        ((u8 *)&ba.sin_port)[1] = 18081 & 0xff;
        ba.sin_addr[0] = 10; ba.sin_addr[2] = 2; ba.sin_addr[3] = 15;
        if (ubind(lfd, &ba) != 0 || ulisten(lfd, 5) != 0) fail("server setup");
        uputs("tcp server: listening 18081\n");

        pid = ufork();
        if (pid < 0) fail("fork server");
        if (pid == 0) {
            user_sockaddr_in_t pa;
            u32 plen = sizeof(pa);
            int afd = uaccept(lfd, &pa, &plen);
            if (afd < 16) { uputs("tcp server child: accept failed\n"); uexit(21); }
            uputs("tcp server child: accepted\n");
            char rb[32];
            i64 rn2 = urecv(afd, rb, sizeof(rb) - 1);
            uputs("tcp server child: recv ");
            uputu64((u64)(i64)rn2);
            uputs("\n");
            if (rn2 < 5) uexit(22);
            rb[rn2] = 0;
            int ok5 = 0;
            for (i64 i = 0; i + 5 <= rn2; i++) {
                if (rb[i] == 'p' && rb[i+1] == 'i' && rb[i+2] == 'n' &&
                    rb[i+3] == 'g' && rb[i+4] == '5') ok5 = 1;
            }
            if (!ok5) uexit(23);
            if (usend(afd, "pong5\n", 6) != 6) uexit(24);
            uclose(afd);
            uexit(0);
        }
        got = uwait4(pid, &st);
        uclose(lfd);
        if (got != pid || status_code(st) != 0) fail("tcp accept child");
        uputs("tcp server: accept answered\n");
    }

    /* Vector pipe I/O across a fork: the parent blocks in readv() before
     * the child writes, and the restarted syscall must see both segments. */
    {
        int vpf[2];
        if (upipe(vpf) != 0) fail("vector pipe create");
        pid = ufork();
        if (pid < 0) fail("fork vector pipe");
        if (pid == 0) {
            user_iovec_t cw[2];
            cw[0].iov_base = (void *)"vec-";
            cw[0].iov_len = 4;
            cw[1].iov_base = (void *)"pipe";
            cw[1].iov_len = 4;
            uexit(uwritev(vpf[1], cw, 2) == 8 ? 0 : 31);
        }
        char vb1[8] = {0}, vb2[8] = {0};
        user_iovec_t cr[2];
        cr[0].iov_base = vb1;
        cr[0].iov_len = 4;
        cr[1].iov_base = vb2;
        cr[1].iov_len = 4;
        i64 vn = ureadv(vpf[0], cr, 2);
        got = uwait4(pid, &st);
        uclose(vpf[0]);
        uclose(vpf[1]);
        if (vn != 8 || got != pid || status_code(st) != 0 ||
            vb1[0] != 'v' || vb1[3] != '-' || vb2[0] != 'p' ||
            vb2[3] != 'e') {
            fail("pipe vector blocking");
        }
        uputs("pipe: vector blocking ok\n");
    }

    /* Signals: a child that resets SIGUSR1 to SIG_DFL and raises it dies
     * by the signal (wait status low 7 bits), and a caught signal aborts
     * the parent's blocked pipe read with -EINTR. */
    {
        pid = ufork();
        if (pid < 0) fail("fork signal child");
        if (pid == 0) {
            user_sigaction_t dfl;
            dfl.handler = SIG_DFL;
            dfl.flags = 0;
            dfl.restorer = 0;
            dfl.mask = 0;
            if (usigaction(10, &dfl, 0) != 0) uexit(41);
            if (ukill(ugetpid(), 10) != 0) uexit(42);
            uexit(43);                  /* only if SIGUSR1 was ignored */
        }
        got = uwait4(pid, &st);
        if (got != pid || (st & 0x7f) != 10) fail("signal death status");
        uputs("signals: default kill ok\n");

        int ipf[2];
        if (upipe(ipf) != 0) fail("eintr pipe create");
        user_sigaction_t sa9;
        sa9.handler = (void *)proc_sig_handler;
        sa9.flags = 0;
        sa9.restorer = 0;
        sa9.mask = 0;
        if (usigaction(10, &sa9, 0) != 0) fail("eintr sigaction");
        i64 self = ugetpid();
        pid = ufork();
        if (pid < 0) fail("fork eintr child");
        if (pid == 0) {
            if (ukill(self, 10) != 0) uexit(51);
            if (uwrite(ipf[1], "z", 1) != 1) uexit(52);
            uexit(0);
        }
        char zb = 0;
        i64 rn = uread(ipf[0], &zb, 1);      /* interrupted by SIGUSR1 */
        if (rn != -4 || g_sig_seen < 1) fail("blocked read EINTR");
        rn = uread(ipf[0], &zb, 1);
        got = uwait4(pid, &st);
        uclose(ipf[0]);
        uclose(ipf[1]);
        if (rn != 1 || zb != 'z' || got != pid || status_code(st) != 0) {
            fail("read after EINTR");
        }
        uputs("signals: blocked read EINTR ok\n");
    }

    /* A wild ring-3 fault kills by SIGSEGV instead of panicking. */
    {
        pid = ufork();
        if (pid < 0) fail("fork segv child");
        if (pid == 0) {
            *(volatile char *)0 = 1;
            uexit(0);                   /* only if the fault was forgiven */
        }
        got = uwait4(pid, &st);
        if (got != pid || (st & 0x7f) != 11) fail("segv death status");
        uputs("signals: segv death ok\n");
    }

    /* Timer preemption: the child writes to a shared file while the
     * parent spins in ring 3 without any syscall. Under the old
     * cooperative scheduler the parent's byte would land first; with
     * preemption the child gets timer slices and its bytes lead. */
    {
        int pfd = uopen("/preempt.txt", O_WRONLY | O_CREAT | O_TRUNC);
        if (pfd < 0) fail("preempt file create");
        uclose(pfd);
        pid = ufork();
        if (pid < 0) fail("fork preempt child");
        if (pid == 0) {
            int cfd = uopen("/preempt.txt", O_WRONLY | O_APPEND);
            if (cfd < 0) uexit(61);
            for (int i = 0; i < 50; i++) {
                if (uwrite(cfd, "c", 1) != 1) uexit(62);
                for (volatile int s = 0; s < 2000; s++) {
                    g_spin += (unsigned long)s;
                }
            }
            uclose(cfd);
            uexit(0);
        }
        for (volatile unsigned long i = 0; i < 60000000UL; i++) {
            g_spin += i;
        }
        pfd = uopen("/preempt.txt", O_WRONLY | O_APPEND);
        if (pfd < 0) fail("preempt parent open");
        if (uwrite(pfd, "P", 1) != 1) fail("preempt parent write");
        uclose(pfd);
        got = uwait4(pid, &st);
        if (got != pid || status_code(st) != 0) fail("preempt child wait");

        char content[64];
        int rfd = uopen("/preempt.txt", O_RDONLY);
        if (rfd < 0) fail("preempt read open");
        i64 n = uread(rfd, content, sizeof(content));
        uclose(rfd);
        uunlink("/preempt.txt");
        int cs = 0;
        for (i64 i = 0; i < n; i++) {
            if (content[i] == 'c') cs++;
        }
        if (n != 51 || cs != 50 || content[0] != 'c' || content[50] != 'P') {
            fail("preemption interleave");
        }
        uputs("sched: timer preemption ok\n");
    }

    uputs("process model ok\n");
    uexit(0);
}
