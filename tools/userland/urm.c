#include "ulib.h"

void _start(void)
{
    const char *path = "/notes.txt";
    if (uaccess(path) < 0) {
        uputs("rm: missing\n");
        uexit(1);
    }
    if (uunlink(path) < 0) {
        uputs("rm: unlink failed\n");
        uexit(1);
    }
    if (uaccess(path) == 0) {
        uputs("rm: still there\n");
        uexit(1);
    }
    uputs("rm ok\n");
    uexit(0);
}
