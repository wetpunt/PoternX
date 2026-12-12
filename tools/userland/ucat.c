/* Tiny cat: print /notes.txt from the writable userfs. */
#include "ulib.h"

void _start(void)
{
    char buf[256];

    int fd = uopen("/notes.txt", O_RDONLY);
    if (fd < 0) {
        uputs("cat: open /notes.txt failed\n");
        uexit(1);
    }

    for (;;) {
        i64 n = uread(fd, buf, sizeof(buf) - 1);
        if (n <= 0) {
            break;
        }
        buf[n] = 0;
        uputs(buf);
    }

    uclose(fd);
    uexit(0);
}
