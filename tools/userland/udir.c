#include "ulib.h"

void _start(void)
{
    i64 r = umkdir("/docs"); if (r < 0) { uputs("mkdir failed "); uputu64((u64)(-r)); uputs("\n"); uexit(1); }
    if (uchdir("/docs") < 0) { uputs("chdir failed\n"); uexit(1); }
    char cwd[64];
    if (ugetcwd(cwd, sizeof(cwd)) < 0) { uputs("getcwd failed\n"); uexit(1); }
    uputs("cwd: "); uputs(cwd); uputs("\n");

    int fd = uopen("note.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) { uputs("open failed\n"); uexit(1); }
    const char *msg = "dirfs ok\n";
    uwrite(fd, msg, ulen(msg));
    uclose(fd);

    user_stat_t st;
    if (ustat("/docs/note.txt", &st) < 0) { uputs("stat failed\n"); uexit(1); }
    uputs("size: "); uputu64((u64)st.st_size); uputs("\n");

    fd = uopen(".", O_RDONLY | O_DIRECTORY);
    if (fd < 0) { uputs("opendir failed "); uputu64((u64)(-fd)); uputs("\n"); uexit(1); }
    char buf[512];
    i64 n = sys3(SYS_GETDENTS64, (u64)fd, (u64)buf, sizeof(buf));
    if (n <= 0) { uputs("getdents failed\n"); uexit(1); }
    uputs("dents ok\n");
    uclose(fd);

    if (uchdir("/") < 0) { uputs("chdir root failed\n"); uexit(1); }
    if (uunlink("/docs/note.txt") < 0) { uputs("unlink failed\n"); uexit(1); }
    if (urmdir("/docs") < 0) { uputs("rmdir failed\n"); uexit(1); }
    uputs("dirfs done\n");
    uexit(0);
}
