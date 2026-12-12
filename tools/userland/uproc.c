/* Static Linux-ABI program: exercises fork/exec/wait and pipes. */
#include "ulib.h"

static int g_value = 5;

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

void _start(void)
{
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

    /* The user window is copied on fork, so parent state survives. */
    pid = ufork();
    if (pid < 0) fail("fork cow");
    if (pid == 0) {
        if (ugetpid() == 1) uexit(5);
        g_value = 99;
        uexit(g_value);
    }
    got = uwait4(pid, &st);
    if (got != pid || status_code(st) != 99) fail("cow child");
    if (g_value != 5) fail("cow parent");
    uputs("fork: private address window\n");

    uputs("process model ok\n");
    uexit(0);
}
