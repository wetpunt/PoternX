/* Tiny ls: list files through getdents64 on the userfs root. */
#include "ulib.h"

void _start(void)
{
    char buf[512];

    int fd = uopen("/", O_RDONLY | O_DIRECTORY);
    if (fd < 0) {
        uputs("ls: open / failed\n");
        uexit(1);
    }

    uputs("ls: /files\n");
    for (;;) {
        i64 n = sys3(SYS_GETDENTS64, (u64)fd, (u64)buf, sizeof(buf));
        if (n <= 0) {
            break;
        }

        u64 off = 0;
        while (off + 19 <= (u64)n) {
            linux_dirent64_t *d = (linux_dirent64_t *)(buf + off);
            u16 reclen = d->d_reclen;
            if (reclen < 20 || off + reclen > (u64)n) {
                break;
            }
            const char *name = buf + off + 19;
            if (name[0] != '.') {
                uputs("  ");
                uputs(name);
                uputs("\n");
            }
            off += reclen;
        }
    }

    uclose(fd);
    uexit(0);
}
