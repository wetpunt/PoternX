#include "ulib.h"

void _start(void)
{
    user_stat_t st;
    if (ustat("/sysinfo.txt", &st) < 0) {
        uputs("stat: failed\n");
        uexit(1);
    }
    uputs("sysinfo size: ");
    uputu64((u64)st.st_size);
    uputs("\nmode: ");
    uputu64((u64)st.st_mode);
    uputs("\n");

    if (uaccess("/sysinfo.txt") < 0) {
        uputs("access: failed\n");
        uexit(1);
    }
    uputs("access ok\n");
    uexit(0);
}
