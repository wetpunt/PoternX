/* Create/overwrite /notes.txt in the writable RAM userfs. */
#include "ulib.h"

void _start(void)
{
    static const char text[] =
        "PoternX userfs is writable.\n"
        "cat and ls can read it back.\n";

    uputs("writefile: creating /notes.txt\n");
    int fd = uopen("/notes.txt", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) {
        uputs("writefile: open failed\n");
        uexit(1);
    }

    i64 n = uwrite(fd, text, sizeof(text) - 1);
    int sync_rc = ufsync(fd);
    uclose(fd);

    if (sync_rc == 0) {
        uputs("writefile: fsync ok\n");
    } else {
        uputs("writefile: fsync failed\n");
    }

    uputs("writefile: wrote ");
    uputu64((u64)(n > 0 ? n : 0));
    uputs(" bytes\n");
    uexit(n > 0 ? 0 : 1);
}
