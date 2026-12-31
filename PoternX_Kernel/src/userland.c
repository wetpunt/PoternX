#include "userland.h"
#include "console.h"
#include "gdt.h"
#include "ahci.h"
#include "ata.h"
#include "nvme.h"
#include "usb.h"
#include "ehci.h"
#include "xhci.h"
#include "io.h"
#include "pit.h"
#include "idt.h"
#include "pmm.h"
#include "rtc.h"
#include "string.h"
#include "hello_elf.h"
#include "info_elf.h"
#include "uheap_elf.h"
#include "cat_elf.h"
#include "ls_elf.h"
#include "ustat_elf.h"
#include "urm_elf.h"
#include "udir_elf.h"
#include "udns_elf.h"
#include "uhttp_elf.h"
#include "abi_elf.h"
#include "proc_elf.h"
#include "net_tcp.h"
#include "writefile_elf.h"
#include "userfs.h"
#include "net_udp.h"
#include "net_config.h"
#include "fatfs.h"
#include "heap.h"
#include "pxal_elf.h"

/* Linux syscall numbers used by the baked test programs. */
#define SYS_READ         0
#define SYS_WRITE        1
#define SYS_OPEN         2
#define SYS_CLOSE        3
#define SYS_STAT         4
#define SYS_FSTAT        5
#define SYS_POLL         7
#define SYS_LSEEK        8
#define SYS_MMAP         9
#define SYS_MPROTECT     10
#define SYS_MUNMAP       11
#define SYS_BRK          12
#define SYS_IOCTL        16
#define SYS_ACCESS       21
#define SYS_SELECT       23
#define SYS_PIPE         22
#define SYS_DUP          32
#define SYS_DUP2         33
#define SYS_NANOSLEEP    35
#define SYS_GETPID       39
#define SYS_FORK         57
#define SYS_EXECVE       59
#define SYS_EXIT         60
#define SYS_EXIT_GROUP   231
#define SYS_SIGALTSTACK  131
#define SYS_WAIT4        61
#define SYS_SHUTDOWN     48
#define SYS_GETSOCKNAME  51
#define SYS_GETPEERNAME  52
#define SYS_FSYNC        74
#define SYS_GETRANDOM   318
#define SYS_MKDIR        83
#define SYS_RMDIR        84
#define SYS_UNLINK       87
#define SYS_RENAME       82
#define SYS_GETTIMEOFDAY 96
#define SYS_GETCWD       79
#define SYS_CHDIR        80
#define SYS_UNAME        122
#define SYS_GETDENTS64   217
#define SYS_CLOCK_GETTIME 228
#define SYS_SOCKET        41
#define SYS_CONNECT       42
#define SYS_ACCEPT        43
#define SYS_SENDTO        44
#define SYS_RECVFROM      45
#define SYS_SENDMSG       46
#define SYS_RECVMSG       47
#define SYS_SENDMMSG      307
#define SYS_BIND          49
#define SYS_LISTEN        50
#define SYS_SETSOCKOPT    54
#define SYS_GETSOCKOPT    55
#define SYS_ACCEPT4       288
#define SYS_GETUID        102
#define SYS_GETGID        104
#define SYS_GETEUID       107
#define SYS_GETEGID       108
#define SYS_GETPPID       110
#define SYS_ARCH_PRCTL    158
#define SYS_GETTID        186
#define SYS_SET_TID_ADDRESS 218
#define SYS_SET_ROBUST_LIST 273
#define SYS_RSEQ          334
#define SYS_READV         19
#define SYS_WRITEV        20
#define SYS_PREAD64       17
#define SYS_PWRITE64      18
#define SYS_FCNTL         72
#define SYS_PIPE2         293
#define SYS_RT_SIGACTION  13
#define SYS_RT_SIGPROCMASK 14
#define SYS_RT_SIGRETURN  15
#define SYS_KILL          62
#define SYS_TGKILL        234
#define SYS_PXAL_VFS      900

/* PoternX App Installer FAT bridge (SYS_PXAL_VFS).  Paths are relative to
 * /apps on the FAT32 volume: db/<repo>.db, bin/<binary>. */
#define PXAL_VFS_READ     1
#define PXAL_VFS_WRITE    2
#define PXAL_VFS_REMOVE   3
#define PXAL_VFS_EXISTS   4
#define PXAL_VFS_LIST     5
#define PXAL_VFS_SIZE     6
#define PXAL_VFS_MAX_SIZE (1024u * 1024u)

#define AF_INET           2
#define SOCK_STREAM       1
#define SOCK_DGRAM        2
#define SOCK_NONBLOCK     0x800u
#define SOCK_CLOEXEC      0x80000u
#define USER_TCP_PORT_BASE 41000u
#define SOL_SOCKET        1
#define IPPROTO_TCP_L     6
#define SO_REUSEADDR_L    2
#define SO_TYPE_L         3
#define SO_ERROR_L        4
#define SO_SNDBUF_L       7
#define SO_RCVBUF_L       8
#define SO_RCVTIMEO_L     20
#define SO_SNDTIMEO_L     21
#define TCP_NODELAY_L     1
#define MSG_DONTWAIT_L    0x40
#define MSG_NOSIGNAL_L    0x4000
#define USER_SOCKET_BASE  16
#define USER_SOCKET_COUNT 4
#define TIOCGWINSZ        0x5413u

#define POLLIN    0x0001u
#define POLLOUT   0x0004u
#define POLLERR   0x0008u
#define POLLHUP   0x0010u
#define POLLNVAL  0x0020u
#define USER_POLL_MAX 32
#define USER_FDSET_BYTES 128u

#define PROT_NONE  0u
#define PROT_READ  1u
#define PROT_WRITE 2u
#define PROT_EXEC  4u
#define MAP_SHARED    0x01u
#define MAP_PRIVATE   0x02u
#define MAP_FIXED     0x10u
#define MAP_ANONYMOUS 0x20u

#define ARCH_SET_FS 0x1002u
#define ARCH_GET_FS 0x1003u

#define CLOCK_REALTIME  0
#define CLOCK_MONOTONIC 1

#define MSR_EFER     0xC0000080u
#define MSR_STAR     0xC0000081u
#define MSR_LSTAR    0xC0000082u
#define MSR_CSTAR    0xC0000083u
#define MSR_SFMASK   0xC0000084u
#define MSR_FS_BASE  0xC0000100u

/* Page tables installed by PotLoader (see PotLoader/stage2.asm). */
#define BASE_PML4  0x70000ULL
#define BASE_PDPT  0x71000ULL
#define BASE_PD    0x72000ULL

#define PT_LOAD 1u
#define ET_EXEC 2u
#define EM_X86_64 62u

#define USERFS_MAX_FDS  8
#define USERFS_MAX_FILES 32
#define USERFS_NAME_MAX 64
#define USERFS_FILE_CAP 4096

#define O_ACCMODE   3u
#define O_RDONLY    0u
#define O_WRONLY    1u
#define O_RDWR      2u
#define O_CREAT     0x40u
#define O_TRUNC     0x200u
#define O_APPEND    0x400u
#define O_DIRECTORY 0x10000u
#define O_NONBLOCK  0x800u
#define O_CLOEXEC   0x80000u

/* fcntl() commands (ABI batch 4) */
#define F_DUPFD          0
#define F_GETFD          1
#define F_SETFD          2
#define F_GETFL          3
#define F_SETFL          4
#define F_DUPFD_CLOEXEC  1030
#define FD_CLOEXEC       1

#define SEEK_SET 0u
#define SEEK_CUR 1u
#define SEEK_END 2u

#define USERFS_T_FILE 1
#define USERFS_T_DIR  2

typedef struct {
    u8  ident[16];
    u16 type;
    u16 machine;
    u32 version;
    u64 entry;
    u64 phoff;
    u64 shoff;
    u32 flags;
    u16 ehsize;
    u16 phentsize;
    u16 phnum;
    u16 shentsize;
    u16 shnum;
    u16 shstrndx;
} PACKED elf64_ehdr_t;

typedef struct {
    u32 type;
    u32 flags;
    u64 offset;
    u64 vaddr;
    u64 paddr;
    u64 filesz;
    u64 memsz;
    u64 align;
} PACKED elf64_phdr_t;

#define USERFS_MAX_OFDS 16
#define USER_OFD_FILE  1
#define USER_OFD_STDIO 2
#define USER_OFD_PIPE_R 3
#define USER_OFD_PIPE_W 4

/* An open file description is shared by dup()/dup2()/fork(). */
typedef struct {
    int used;
    int refs;
    int kind;                       /* USER_OFD_* */
    int file;                       /* 0 = root directory, otherwise slot + 1 */
    int stdio;                      /* 0/1/2 for USER_OFD_STDIO */
    int pipe;                       /* index into g_user_pipes for pipe kinds */
    u64 offset;
    u64 flags;
} user_open_t;

typedef struct {
    int used;
    int ofd;                        /* index into g_user_open */
    int cloexec;                    /* close on execve() */
} user_file_t;

typedef struct {
    int used;
    int type; /* USERFS_T_FILE/USERFS_T_DIR */
    char name[USERFS_NAME_MAX]; /* absolute path, no trailing slash except root */
    char data[USERFS_FILE_CAP];
    u32 size;
} userfs_slot_t;

typedef struct {
    int fd;
    u16 events;
    u16 revents;
} user_pollfd_t;

typedef struct {
    u64 iov_base;
    u64 iov_len;
} user_iovec_t;

/* Per-process socket descriptor: a pool index plus a cloexec flag. */
typedef struct {
    int used;
    int sock;                       /* index into g_sock_pool, -1 = none */
    int cloexec;
} user_sockfd_t;

typedef struct {
    u16 ws_row;
    u16 ws_col;
    u16 ws_xpixel;
    u16 ws_ypixel;
} user_winsize_t;

typedef struct {
    int  used;
    int  refs;                      /* descriptor slots sharing this socket */
    int  domain;
    int  type;
    u16  local_port;
    u16  peer_port;
    u8   peer[4];
    int  connected;
    int  bound;
    int  listening;
    int  backlog;
    int  nonblock;
    int  reuseaddr;
    int  nodelay;
    int  so_error;
    u32  rcv_timeout_ms;            /* 0 = default 2000 ms */
    u32  snd_timeout_ms;
    net_tcp_session_t tcp;
} user_socket_t;

/* A pipe is an in-kernel ring buffer referenced by two shared descriptions. */
#define USER_PIPE_MAX 8
#define USER_PIPE_CAP 4096
typedef struct {
    int used;
    int readers;                    /* endpoint descriptions still open */
    int writers;
    u32 head;
    u32 count;
    u8  buf[USER_PIPE_CAP];
} user_pipe_t;

/* A cooperative process: one address window, one register image, one fd set. */
#define PROC_MAX 6
#define PROC_BLOCKED 1
#define PROC_READY   2
#define PROC_RUNNING 3
#define PROC_ZOMBIE  4

/* One live mmap region (anonymous regions are tracked only when they
 * back a file that MAP_SHARED writes must flush to). */
#define USER_MAP_MAX 8
typedef struct {
    int used;
    u64 addr;
    u64 len;                        /* rounded length */
    int file;                       /* userfs slot (1-based), 0 = anonymous */
    u64 off;
    int shared;
    int prot;
} user_map_t;

typedef struct {
    int state;
    int pid;
    int ppid;
    int exit_status;
    u64 window_phys;                /* owned 2 MiB base, USER_LOAD_BASE for
                                       the root, 0 when COW-shared */
    u64 pt_phys;                    /* page-table page of the user window */
    u64 cr3;
    u64 user_rsp;
    u64 user_rip;
    u64 user_rflags;
    syscall_frame_t regs;
    user_file_t files[USERFS_MAX_FDS];
    user_sockfd_t sockets[USER_SOCKET_COUNT];
    char cwd[USERFS_NAME_MAX];
    u64 brk;
    u64 mmap_floor;
    u64 fs_base;
    u64 clear_tid;
    u64 robust_list;
    user_map_t maps[USER_MAP_MAX];
    /* Minimal signals (batch 8): dispositions are 0 = SIG_DFL, 1 = SIG_IGN,
     * anything else is a user handler address. Delivery happens on syscall
     * boundaries only (handlers are invoked from the dispatch wrapper). */
    u64 sig_handlers[65];
    u64 sig_restorer[65];
    u64 sig_saflags[65];
    u64 sig_samask[65];
    u64 sig_pending;                  /* bit (signo-1) */
    u64 sig_blocked;
    int sig_sender;                   /* pid that sent the latest signal */
    int sig_restart_blocked;          /* woken from a blocking syscall */
    int exit_signal;                  /* terminating signal, 0 = exited */
} user_proc_t;

static user_open_t g_user_open[USERFS_MAX_OFDS];
static user_pipe_t g_user_pipes[USER_PIPE_MAX];

/* Sockets live in a shared pool (like open descriptions) so that fork,
 * dup and dup2 can share one connection by reference count. */
#define USER_SOCKET_POOL (PROC_MAX * USER_SOCKET_COUNT)
static user_socket_t g_sock_pool[USER_SOCKET_POOL];
static user_proc_t g_procs[PROC_MAX];
static user_proc_t *g_current;
static syscall_frame_t *g_active_frame;
static int g_next_pid = 1;
static volatile int g_session_done;
static int g_session_status;
static char g_userfs_cwd_seed[USERFS_NAME_MAX] = "/";

static userfs_slot_t g_userfs[USERFS_MAX_FILES];
static int g_userfs_ready;

#define USER_WINDOW_SIZE (USER_LOAD_END - USER_LOAD_BASE)

/* The file, socket, address-space and cwd state belongs to the running
 * process; the RAM filesystem and open-description table are shared. */
#define g_user_files    (g_current->files)
#define g_user_sockets  (g_current->sockets)
#define g_user_brk      (g_current->brk)
#define g_user_mmap_floor (g_current->mmap_floor)
#define g_user_fs_base  (g_current->fs_base)
#define g_user_clear_tid (g_current->clear_tid)
#define g_user_robust_list (g_current->robust_list)
#define g_userfs_cwd    (g_current ? g_current->cwd : g_userfs_cwd_seed)

static void user_block_current(void);
static void proc_wake_all(void);

static void reset_user_files(void)
{
    if (!g_current) return;
    memset(g_user_files, 0, sizeof(g_user_files));
    memset(g_user_sockets, 0, sizeof(g_user_sockets));
}


/* Resolve a descriptor in the file table to its shared open description. */
static user_open_t *user_ofd_get(int fd)
{
    if (fd < 0 || fd >= USERFS_MAX_FDS) return 0;
    user_file_t *slot = &g_user_files[fd];
    if (!slot->used) return 0;
    if (slot->ofd < 0 || slot->ofd >= USERFS_MAX_OFDS) return 0;
    if (!g_user_open[slot->ofd].used) return 0;
    return &g_user_open[slot->ofd];
}

static int user_ofd_alloc(void)
{
    for (int i = 0; i < USERFS_MAX_OFDS; i++) {
        if (!g_user_open[i].used) return i;
    }
    return -1;
}

static int user_fd_alloc_from(int min_fd)
{
    if (min_fd < 3) min_fd = 3;
    for (int fd = min_fd; fd < USERFS_MAX_FDS; fd++) {
        if (!g_user_files[fd].used) return fd;
    }
    return -1;
}

static int user_fd_alloc(void)
{
    return user_fd_alloc_from(3);
}

static void user_ofd_release(user_open_t *ofd)
{
    if (!ofd->used || ofd->refs <= 0) return;
    ofd->refs--;
    if (ofd->refs > 0) return;

    if (ofd->kind == USER_OFD_PIPE_R || ofd->kind == USER_OFD_PIPE_W) {
        int pi = ofd->pipe;
        if (pi >= 0 && pi < USER_PIPE_MAX && g_user_pipes[pi].used) {
            user_pipe_t *pipe = &g_user_pipes[pi];
            if (ofd->kind == USER_OFD_PIPE_R) {
                if (pipe->readers > 0) pipe->readers--;
            } else {
                if (pipe->writers > 0) pipe->writers--;
            }
            if (pipe->readers == 0 && pipe->writers == 0) {
                memset(pipe, 0, sizeof(*pipe));
            }
        }
    }
    memset(ofd, 0, sizeof(*ofd));
}

static void user_fd_release(int fd)
{
    if (fd < 0 || fd >= USERFS_MAX_FDS) return;
    user_file_t *slot = &g_user_files[fd];
    if (slot->used && slot->ofd >= 0 && slot->ofd < USERFS_MAX_OFDS) {
        user_ofd_release(&g_user_open[slot->ofd]);
    }
    memset(slot, 0, sizeof(*slot));
}

static void user_fd_attach(int fd, int ofd_index)
{
    g_user_files[fd].used = 1;
    g_user_files[fd].ofd = ofd_index;
    g_user_files[fd].cloexec = 0;
    g_user_open[ofd_index].used = 1;
    g_user_open[ofd_index].refs = 1;
}

/* Drop every descriptor that referenced a filesystem slot. */
static void user_fd_drop_slot(int slot)
{
    for (int i = 0; i < USERFS_MAX_OFDS; i++) {
        if (g_user_open[i].used && g_user_open[i].kind == USER_OFD_FILE &&
            g_user_open[i].file == slot) {
            memset(&g_user_open[i], 0, sizeof(g_user_open[i]));
        }
    }
    for (int fd = 3; fd < USERFS_MAX_FDS; fd++) {
        if (!g_user_files[fd].used) continue;
        int oi = g_user_files[fd].ofd;
        if (oi < 0 || oi >= USERFS_MAX_OFDS || !g_user_open[oi].used) {
            memset(&g_user_files[fd], 0, sizeof(g_user_files[fd]));
        }
    }
}

static int user_range_ok(u64 addr, u64 len)
{
    if (len == 0) {
        return 1;
    }
    if (addr < USER_LOAD_BASE || addr >= USER_LOAD_END) {
        return 0;
    }
    return len <= USER_LOAD_END - addr;
}

static int user_strnlen(u64 addr, u64 max, u64 *len_out)
{
    const char *s = (const char *)(uintptr_t)addr;
    for (u64 i = 0; i < max; i++) {
        if (!user_range_ok(addr + i, 1)) {
            return -1;
        }
        if (s[i] == 0) {
            *len_out = i;
            return 0;
        }
    }
    return -1;
}

static int userfs_normalize(const char *path, char *out)
{
    char tmp[USERFS_NAME_MAX];
    int ti = 0;
    const char *p = path ? path : g_userfs_cwd;
    if (!*p) p = g_userfs_cwd;
    if (*p != '/') {
        const char *c = g_userfs_cwd;
        while (*c && ti < (int)sizeof(tmp) - 1) tmp[ti++] = *c++;
        if (ti == 0) tmp[ti++] = '/';
    } else {
        tmp[ti++] = '/';
    }
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *seg = p;
        int sl = 0;
        while (p[sl] && p[sl] != '/') sl++;
        if (sl == 1 && seg[0] == '.') {
        } else if (sl == 2 && seg[0] == '.' && seg[1] == '.') {
            if (ti > 1) {
                if (tmp[ti - 1] == '/') ti--;
                while (ti > 1 && tmp[ti - 1] != '/') ti--;
            }
        } else {
            if (ti > 1 && tmp[ti - 1] != '/') { if (ti < (int)sizeof(tmp) - 1) tmp[ti++] = '/'; }
            for (int i = 0; i < sl && ti < (int)sizeof(tmp) - 1; i++) tmp[ti++] = seg[i];
        }
        p += sl;
    }
    if (ti <= 0) { tmp[0] = '/'; ti = 1; }
    if (ti > 1 && tmp[ti - 1] == '/') ti--;
    tmp[ti] = 0;
    if (ti >= USERFS_NAME_MAX) return -36; /* -ENAMETOOLONG */
    strcpy(out, tmp);
    return (!strcmp(out, "/")) ? 1 : 0;
}

/* Copy a user path and normalize to absolute path. Returns 1 for root. */
static int userfs_copy_name(u64 path_addr, char *out)
{
    char raw[USERFS_NAME_MAX];
    u64 len = 0;
    if (user_strnlen(path_addr, sizeof(raw) - 1, &len) != 0) return -14;
    memcpy(raw, (const void *)(uintptr_t)path_addr, len);
    raw[len] = 0;
    return userfs_normalize(raw, out);
}

static int userfs_find(const char *name)
{
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(name ? name : "/", norm);
    if (r < 0) return 0;
    if (r == 1) return -2; /* root */
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (g_userfs[i].used && !strcmp(norm, g_userfs[i].name)) return (int)i + 1;
    }
    return 0;
}

static int userfs_parent_dir(const char *path, char *out)
{
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(path, norm);
    if (r < 0) return -22;
    if (r == 1) { strcpy(out, "/"); return -22; }
    char *slash = strrchr(norm, '/');
    if (!slash || slash == norm) { strcpy(out, "/"); return 0; }
    *slash = 0;
    strcpy(out, norm);
    return 0;
}

static int userfs_parent_exists(const char *path)
{
    char parent[USERFS_NAME_MAX];
    if (userfs_parent_dir(path, parent) != 0) return 0;
    if (!strcmp(parent, "/")) return 1;
    int slot = userfs_find(parent);
    return slot > 0 && g_userfs[slot - 1].type == USERFS_T_DIR;
}

/* Seed the writable RAM fs from the generated table once per boot. */
static void userfs_init(void)
{
    if (g_userfs_ready) return;
    memset(g_userfs, 0, sizeof(g_userfs));
    strcpy(g_userfs_cwd, "/");

    for (u32 i = 0; i < USERFS_COUNT && i < USERFS_MAX_FILES; i++) {
        char norm[USERFS_NAME_MAX];
        int nr = userfs_normalize(userfs_files[i].name, norm);
        if (nr < 0 || nr == 1) continue;
        if (userfs_find(norm) != 0) continue;
        /* create missing parents as dirs (single level deep enough for embedded fs) */
        char parent[USERFS_NAME_MAX];
        if (userfs_parent_dir(norm, parent) == 0 && strcmp(parent, "/") != 0) {
            int ps = userfs_find(parent);
            if (ps == 0) {
                for (u32 d = 0; d < USERFS_MAX_FILES; d++) {
                    if (g_userfs[d].used) continue;
                    memset(&g_userfs[d], 0, sizeof(g_userfs[d]));
                    strcpy(g_userfs[d].name, parent);
                    g_userfs[d].type = USERFS_T_DIR;
                    g_userfs[d].used = 1;
                    break;
                }
            }
        }
        int slot = -1;
        for (u32 j = 0; j < USERFS_MAX_FILES; j++) { if (!g_userfs[j].used) { slot = (int)j; break; } }
        if (slot < 0) break;
        u32 size = userfs_files[i].size;
        if (size > USERFS_FILE_CAP) size = USERFS_FILE_CAP;
        strcpy(g_userfs[slot].name, norm);
        memcpy(g_userfs[slot].data, userfs_files[i].data, size);
        if (size < USERFS_FILE_CAP) g_userfs[slot].data[size] = 0;
        g_userfs[slot].size = size;
        g_userfs[slot].type = USERFS_T_FILE;
        g_userfs[slot].used = 1;
    }
    g_userfs_ready = 1;
}

void userfs_kernel_init(void)
{
    userfs_init();
}

/* ---------------------------------------------------------------------- */
/* Persistent userfs snapshot (two slots + one commit header)             */
/* ---------------------------------------------------------------------- */

#define USERFS_DISK_SIZE      (USERFS_DISK_SLOT_SECTORS * 512u)
#define USERFS_DISK_MAGIC     0x31534650u   /* "PFS1" */
#define USERFS_DISK_VERSION   1u            /* legacy */
#define USERFS_DISK_VERSION2  2u            /* adds trailing generation */
#define USERFS_DISK_VERSION3  3u            /* 4 KiB files, 288-sector slots */
#define USERFS_HDR_MAGIC      0x32534650u   /* "PFS2" */
#define USERFS_HDR_VERSION    1u
#define USERFS_HDR_SIZE       512u

#define USERFS_SLOT_LBA(slot) \
    (USERFS_DISK_LBA + (u32)(slot) * USERFS_DISK_SLOT_SECTORS)

typedef struct {
    u32 magic;
    u32 version;
    u32 initialized;
    u32 count;
    u32 checksum;
    char cwd[USERFS_NAME_MAX];
    userfs_slot_t slots[USERFS_MAX_FILES];
    u32 generation;                    /* outside the legacy checksum */
} PACKED userfs_disk_t;

typedef union {
    userfs_disk_t fs;
    u8 raw[USERFS_DISK_SIZE];
} userfs_disk_buf_t;

typedef struct {
    u32 magic;
    u32 version;
    u32 active;
    u32 gen[2];
    u32 checksum;
} PACKED userfs_disk_header_t;

typedef union {
    userfs_disk_header_t hdr;
    u8 raw[USERFS_HDR_SIZE];
} userfs_header_buf_t;

#define USERFS_DISK_CORE_SIZE (sizeof(userfs_disk_t) - sizeof(u32))
#define USERFS_HDR_CRC_OFF    (5u * sizeof(u32))

static userfs_disk_buf_t g_userfs_disk;
static userfs_header_buf_t g_userfs_header;
static u32 g_userfs_gen[2];
static u32 g_userfs_active;
static int g_userfs_dirty;

static u32 userfs_checksum(const void *data, u32 len)
{
    const u8 *p = (const u8 *)data;
    u32 h = 0x811C9DC5u;
    for (u32 i = 0; i < len; i++) {
        h ^= p[i];
        h *= 0x01000193u;
    }
    return h;
}

static int userfs_bounded_string(const char *str, u32 cap)
{
    for (u32 i = 0; i < cap; i++) if (str[i] == 0) return 1;
    return 0;
}

static int userfs_header_valid(userfs_disk_header_t *h)
{
    u32 stored = h->checksum;
    h->checksum = 0;
    u32 calc = userfs_checksum(h, USERFS_HDR_CRC_OFF);
    h->checksum = stored;

    return h->magic == USERFS_HDR_MAGIC &&
           h->version == USERFS_HDR_VERSION &&
           h->active < USERFS_DISK_SLOTS &&
           stored == calc;
}

static int userfs_slot_valid(userfs_disk_t *d)
{
    u32 stored = d->checksum;
    d->checksum = 0;
    u32 calc = userfs_checksum(d, USERFS_DISK_CORE_SIZE);
    d->checksum = stored;

    if (d->magic != USERFS_DISK_MAGIC ||
        (d->version != USERFS_DISK_VERSION &&
         d->version != USERFS_DISK_VERSION2 &&
         d->version != USERFS_DISK_VERSION3)) return 0;
    if (stored != calc) return 0;
    if (!d->initialized) return 0;
    if (d->count > USERFS_MAX_FILES) return 0;
    if (!userfs_bounded_string(d->cwd, sizeof(d->cwd))) return 0;

    for (u32 i = 0; i < d->count; i++) {
        userfs_slot_t *slot = &d->slots[i];
        if (!slot->used) return 0;
        if (slot->type != USERFS_T_FILE && slot->type != USERFS_T_DIR) return 0;
        if (!userfs_bounded_string(slot->name, sizeof(slot->name))) return 0;
        if (slot->size > USERFS_FILE_CAP) return 0;
    }
    return 1;
}

static void userfs_apply_slot(userfs_disk_t *d)
{
    userfs_init();
    memset(g_userfs, 0, sizeof(g_userfs));
    for (u32 i = 0; i < d->count; i++) {
        memcpy(&g_userfs[i], &d->slots[i], sizeof(g_userfs[i]));
        g_userfs[i].used = 1;
    }

    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(d->cwd, norm);
    strcpy(g_userfs_cwd, r == 0 ? norm : "/");
    reset_user_files();
}

void userfs_mark_dirty(void)
{
    userfs_init();
    g_userfs_dirty = 1;
}

/* Snapshot disk access in priority order: NVMe DMA, AHCI DMA, EHCI,
 * xHCI, UHCI, then legacy ATA PIO (the 128-sector chunking below
 * suits all of them; PIO caps a command at 255 sectors). */
static int disk_read_sectors(u32 lba, u16 count, void *buf)
{
    if (nvme_available()) return nvme_read_sectors(lba, count, buf);
    if (ahci_available()) return ahci_read_sectors(lba, count, buf);
    if (ehci_available()) return ehci_read_sectors(lba, count, buf);
    if (xhci_available()) return xhci_read_sectors(lba, count, buf);
    if (usb_available()) return usb_read_sectors(lba, count, buf);
    return ata_read_sectors(lba, count, buf);
}

static int disk_write_sectors(u32 lba, u16 count, const void *buf)
{
    if (nvme_available()) return nvme_write_sectors(lba, count, buf);
    if (ahci_available()) return ahci_write_sectors(lba, count, buf);
    if (ehci_available()) return ehci_write_sectors(lba, count, buf);
    if (xhci_available()) return xhci_write_sectors(lba, count, buf);
    if (usb_available()) return usb_write_sectors(lba, count, buf);
    return ata_write_sectors(lba, count, buf);
}

int userfs_disk_read(u32 lba, u16 count, void *buf)
{
    return disk_read_sectors(lba, count, buf);
}

int userfs_disk_write(u32 lba, u16 count, const void *buf)
{
    return disk_write_sectors(lba, count, buf);
}

/* The PIO driver takes at most 255 sectors per command, so a 288-sector
 * v3 slot moves in 128-sector chunks. */
static int userfs_disk_read_slot(u32 slot, void *buf)
{
    u32 done = 0;
    while (done < USERFS_DISK_SLOT_SECTORS) {
        u32 chunk = USERFS_DISK_SLOT_SECTORS - done;
        if (chunk > 128u) chunk = 128u;
        if (disk_read_sectors(USERFS_SLOT_LBA(slot) + done, (u16)chunk,
                             (u8 *)buf + done * 512u) != 0) return -1;
        done += chunk;
    }
    return 0;
}

static int userfs_disk_write_slot(u32 slot, const void *buf)
{
    u32 done = 0;
    while (done < USERFS_DISK_SLOT_SECTORS) {
        u32 chunk = USERFS_DISK_SLOT_SECTORS - done;
        if (chunk > 128u) chunk = 128u;
        if (disk_write_sectors(USERFS_SLOT_LBA(slot) + done, (u16)chunk,
                              (const u8 *)buf + done * 512u) != 0) return -1;
        done += chunk;
    }
    return 0;
}

int userfs_save(void)
{
    userfs_init();

    userfs_disk_header_t *h = &g_userfs_header.hdr;
    int have_header = 0;
    if (disk_read_sectors(USERFS_DISK_HEADER_LBA, 1, g_userfs_header.raw) == 0 &&
        userfs_header_valid(h)) {
        have_header = 1;
        g_userfs_active = h->active;
        g_userfs_gen[0] = h->gen[0];
        g_userfs_gen[1] = h->gen[1];
    } else {
        /* No v3 header yet (fresh or migrated image): keep any generation
         * numbers a legacy load recovered, so they stay monotonic. */
        g_userfs_active = 0;
    }

    u32 slot = have_header ? (g_userfs_active ^ 1u) : 0u;
    u32 generation = g_userfs_gen[slot] + 1u;
    if (generation == 0) generation = 1;

    userfs_disk_t *d = &g_userfs_disk.fs;
    memset(g_userfs_disk.raw, 0, sizeof(g_userfs_disk.raw));
    d->magic = USERFS_DISK_MAGIC;
    d->version = USERFS_DISK_VERSION3;
    d->initialized = 1;
    d->generation = generation;
    memcpy(d->cwd, g_userfs_cwd, strlen(g_userfs_cwd) + 1);

    u32 n = 0;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (!g_userfs[i].used) continue;
        memcpy(&d->slots[n], &g_userfs[i], sizeof(g_userfs[i]));
        n++;
    }
    d->count = n;
    d->checksum = userfs_checksum(d, USERFS_DISK_CORE_SIZE);

    if (userfs_disk_write_slot(slot, g_userfs_disk.raw) != 0) return -1;

    memset(g_userfs_header.raw, 0, sizeof(g_userfs_header.raw));
    h->magic = USERFS_HDR_MAGIC;
    h->version = USERFS_HDR_VERSION;
    h->active = slot;
    h->gen[slot] = generation;
    h->gen[slot ^ 1u] = g_userfs_gen[slot ^ 1u];
    h->checksum = 0;
    h->checksum = userfs_checksum(h, USERFS_HDR_CRC_OFF);

    if (disk_write_sectors(USERFS_DISK_HEADER_LBA, 1,
                          g_userfs_header.raw) != 0) return -1;

    g_userfs_active = slot;
    g_userfs_gen[slot] = generation;
    g_userfs_dirty = 0;
    return 0;
}

int userfs_autosave(void)
{
    if (!g_userfs_dirty) return 0;
    return userfs_save();
}

/* Legacy v2 layout: 128-sector slots at 4096/4224, header at 4352,
 * 32 files of at most 1 KiB. Read once and migrate into the v3 RAM fs;
 * the next save writes the new format. */
#define USERFS_LEGACY_SLOT_SECTORS 128u
#define USERFS_LEGACY_FILE_CAP     1024u
#define USERFS_LEGACY_HEADER_LBA   4352u
#define USERFS_LEGACY_SLOT_LBA(s)  (4096u + (u32)(s) * USERFS_LEGACY_SLOT_SECTORS)

typedef struct {
    int used;
    int type;
    char name[USERFS_NAME_MAX];
    char data[USERFS_LEGACY_FILE_CAP];
    u32 size;
} PACKED userfs_legacy_slot_t;

typedef struct {
    u32 magic;
    u32 version;
    u32 initialized;
    u32 count;
    u32 checksum;
    char cwd[USERFS_NAME_MAX];
    userfs_legacy_slot_t slots[USERFS_MAX_FILES];
    u32 generation;
} PACKED userfs_legacy_disk_t;

#define USERFS_LEGACY_CORE_SIZE (sizeof(userfs_legacy_disk_t) - sizeof(u32))

static int userfs_legacy_valid(userfs_legacy_disk_t *d)
{
    u32 stored = d->checksum;
    d->checksum = 0;
    u32 calc = userfs_checksum(d, USERFS_LEGACY_CORE_SIZE);
    d->checksum = stored;
    if (d->magic != USERFS_DISK_MAGIC ||
        (d->version != USERFS_DISK_VERSION &&
         d->version != USERFS_DISK_VERSION2)) return 0;
    if (stored != calc || !d->initialized) return 0;
    if (d->count > USERFS_MAX_FILES) return 0;
    if (!userfs_bounded_string(d->cwd, sizeof(d->cwd))) return 0;
    for (u32 i = 0; i < d->count; i++) {
        userfs_legacy_slot_t *s = &d->slots[i];
        if (!s->used) return 0;
        if (s->type != USERFS_T_FILE && s->type != USERFS_T_DIR) return 0;
        if (!userfs_bounded_string(s->name, sizeof(s->name))) return 0;
        if (s->size > USERFS_LEGACY_FILE_CAP) return 0;
    }
    return 1;
}

/* Returns 0 when a legacy snapshot was applied, 1 when none is usable. */
static int userfs_load_legacy(int prefer_previous)
{
    userfs_disk_header_t *h = &g_userfs_header.hdr;
    u32 active = 0;
    int have_header = 0;
    if (disk_read_sectors(USERFS_LEGACY_HEADER_LBA, 1,
                         g_userfs_header.raw) == 0 &&
        userfs_header_valid(h)) {
        have_header = 1;
        active = h->active;
        g_userfs_gen[0] = h->gen[0];
        g_userfs_gen[1] = h->gen[1];
    }

    userfs_legacy_disk_t *d = (userfs_legacy_disk_t *)g_userfs_disk.raw;
    u32 start = have_header && prefer_previous ? (active ^ 1u) : active;
    for (u32 attempt = 0; attempt < USERFS_DISK_SLOTS; attempt++) {
        u32 slot = (start + attempt) & 1u;
        if (disk_read_sectors(USERFS_LEGACY_SLOT_LBA(slot),
                             USERFS_LEGACY_SLOT_SECTORS,
                             g_userfs_disk.raw) != 0) return -1;
        if (!userfs_legacy_valid(d)) continue;

        userfs_init();
        memset(g_userfs, 0, sizeof(g_userfs));
        for (u32 i = 0; i < d->count; i++) {
            userfs_legacy_slot_t *src = &d->slots[i];
            userfs_slot_t *dst = &g_userfs[i];
            dst->used = 1;
            dst->type = src->type;
            memcpy(dst->name, src->name, sizeof(dst->name));
            memcpy(dst->data, src->data, src->size);
            dst->size = src->size;
        }
        char norm[USERFS_NAME_MAX];
        int r = userfs_normalize(d->cwd, norm);
        strcpy(g_userfs_cwd, r == 0 ? norm : "/");
        reset_user_files();
        g_userfs_active = slot;
        g_userfs_dirty = 1;                 /* pending migration to v3 */
        return 0;
    }
    return 1;
}

static int userfs_load_from(int prefer_previous)
{
    userfs_disk_header_t *h = &g_userfs_header.hdr;
    int have_header = 0;
    if (disk_read_sectors(USERFS_DISK_HEADER_LBA, 1, g_userfs_header.raw) == 0 &&
        userfs_header_valid(h)) {
        have_header = 1;
        g_userfs_active = h->active;
        g_userfs_gen[0] = h->gen[0];
        g_userfs_gen[1] = h->gen[1];
    }

    userfs_disk_t *d = &g_userfs_disk.fs;
    if (have_header) {
        u32 start = prefer_previous ? (g_userfs_active ^ 1u) : g_userfs_active;
        for (u32 attempt = 0; attempt < USERFS_DISK_SLOTS; attempt++) {
            u32 slot = (start + attempt) & 1u;
            if (userfs_disk_read_slot(slot, g_userfs_disk.raw) != 0) return -1;
            if (!userfs_slot_valid(d)) continue;
            userfs_apply_slot(d);
            g_userfs_active = slot;
            g_userfs_dirty = 0;
            return 0;
        }
        return userfs_load_legacy(prefer_previous);
    }

    /* No usable commit header: pick the newest valid slot by generation. */
    int best = -1;
    u32 best_gen = 0;
    for (u32 slot = 0; slot < USERFS_DISK_SLOTS; slot++) {
        if (userfs_disk_read_slot(slot, g_userfs_disk.raw) != 0) return -1;
        if (!userfs_slot_valid(d)) continue;
        if (best < 0 || d->generation >= best_gen) {
            best = (int)slot;
            best_gen = d->generation;
        }
    }
    if (best < 0) return userfs_load_legacy(prefer_previous);

    if (userfs_disk_read_slot((u32)best, g_userfs_disk.raw) != 0) return -1;
    userfs_apply_slot(d);
    g_userfs_active = (u32)best;
    g_userfs_gen[(u32)best] = best_gen;
    g_userfs_gen[(u32)best ^ 1u] = 0;
    g_userfs_dirty = 0;
    return 0;
}

int userfs_load(void)
{
    return userfs_load_from(0);
}

int userfs_load_previous(void)
{
    return userfs_load_from(1);
}

static const char *userfs_basename_ptr(const char *path)
{
    const char *b = strrchr(path, '/');
    return b ? b + 1 : path;
}

static int userfs_in_dir(const char *path, const char *dir)
{
    char npath[USERFS_NAME_MAX], ndir[USERFS_NAME_MAX];
    if (userfs_normalize(path, npath) < 0) return 0;
    if (userfs_normalize(dir ? dir : g_userfs_cwd, ndir) < 0) return 0;
    if (!strcmp(npath, ndir)) return 0;
    size_t dl = strlen(ndir);
    const char *rest = NULL;
    if (!strcmp(ndir, "/")) rest = npath + 1;
    else if (!strncmp(npath, ndir, dl) && npath[dl] == '/') rest = npath + dl + 1;
    else return 0;
    if (!*rest || strchr(rest, '/')) return 0;
    return 1;
}

int userfs_kernel_count(void)
{
    userfs_init();
    int n = 0;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (g_userfs[i].used && userfs_in_dir(g_userfs[i].name, g_userfs_cwd)) n++;
    }
    return n;
}

const char *userfs_kernel_name(int index)
{
    userfs_init();
    int seen = 0;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (!g_userfs[i].used) continue;
        if (!userfs_in_dir(g_userfs[i].name, g_userfs_cwd)) continue;
        if (seen == index) return userfs_basename_ptr(g_userfs[i].name);
        seen++;
    }
    return NULL;
}

u32 userfs_kernel_size(int index)
{
    userfs_init();
    int seen = 0;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (!g_userfs[i].used) continue;
        if (!userfs_in_dir(g_userfs[i].name, g_userfs_cwd)) continue;
        if (seen == index) return g_userfs[i].size;
        seen++;
    }
    return 0;
}

int userfs_kernel_read(const char *name, char *buf, u32 cap)
{
    userfs_init();
    if (!buf || cap == 0) return -1;
    int slot = userfs_find(name);
    if (slot <= 0 || g_userfs[slot - 1].type != USERFS_T_FILE) { buf[0] = 0; return -1; }
    userfs_slot_t *f = &g_userfs[slot - 1];
    u32 n = f->size; if (n > cap - 1) n = cap - 1;
    memcpy(buf, f->data, n); buf[n] = 0;
    return (int)n;
}

int userfs_kernel_write(const char *name, const char *data, u32 len)
{
    userfs_init();
    if (!name || !*name) return -1;
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(name, norm);
    if (r < 0 || r == 1) return -1;
    if (!userfs_parent_exists(norm)) return -1;
    if (len > USERFS_FILE_CAP) len = USERFS_FILE_CAP;
    int slot = userfs_find(norm);
    if (slot > 0 && g_userfs[slot - 1].type == USERFS_T_DIR) return -1;
    if (slot <= 0) {
        for (u32 i = 0; i < USERFS_MAX_FILES; i++) { if (!g_userfs[i].used) { slot = (int)i + 1; break; } }
        if (slot <= 0) return -1;
        memset(&g_userfs[slot - 1], 0, sizeof(g_userfs[slot - 1]));
        strcpy(g_userfs[slot - 1].name, norm);
        g_userfs[slot - 1].type = USERFS_T_FILE;
        g_userfs[slot - 1].used = 1;
    }
    userfs_slot_t *f = &g_userfs[slot - 1];
    if (data && len) memcpy(f->data, data, len);
    if (len < USERFS_FILE_CAP) f->data[len] = 0;
    f->size = len;
    userfs_mark_dirty();
    return (int)len;
}

int userfs_kernel_unlink(const char *name)
{
    userfs_init();
    int slot = userfs_find(name);
    if (slot <= 0) return -1;
    if (g_userfs[slot - 1].type == USERFS_T_DIR) {
        for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
            if (!g_userfs[i].used) continue;
            if (userfs_in_dir(g_userfs[i].name, g_userfs[slot - 1].name)) return -1;
        }
    }
    memset(&g_userfs[slot - 1], 0, sizeof(g_userfs[slot - 1]));
    user_fd_drop_slot(slot);
    userfs_mark_dirty();
    return 0;
}

int userfs_kernel_rename(const char *old_name, const char *new_name)
{
    userfs_init();
    char norm_new[USERFS_NAME_MAX];
    if (userfs_normalize(new_name ? new_name : "", norm_new) <= 0) return -1;
    if (!userfs_parent_exists(norm_new)) return -1;
    int old_slot = userfs_find(old_name);
    if (old_slot <= 0) return -1;
    int new_slot = userfs_find(norm_new);
    if (new_slot > 0 && new_slot != old_slot) {
        if (g_userfs[new_slot - 1].type == USERFS_T_DIR) return -1;
        memset(&g_userfs[new_slot - 1], 0, sizeof(g_userfs[new_slot - 1]));
        user_fd_drop_slot(new_slot);
    }
    strcpy(g_userfs[old_slot - 1].name, norm_new);
    userfs_mark_dirty();
    return 0;
}

int userfs_kernel_stat(const char *name, u32 *size_out, u32 *mode_out)
{
    userfs_init();
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(name ? name : "/", norm);
    if (r < 0) return -1;
    if (r == 1) { if (size_out) *size_out = 0; if (mode_out) *mode_out = 0040755; return 0; }
    int slot = userfs_find(norm);
    if (slot <= 0) return -1;
    if (size_out) *size_out = g_userfs[slot - 1].size;
    if (mode_out) *mode_out = (g_userfs[slot - 1].type == USERFS_T_DIR) ? 0040755 : 0100644;
    return 0;
}

int userfs_kernel_mkdir(const char *name)
{
    userfs_init();
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(name ? name : "", norm);
    if (r < 0 || r == 1) return -1;
    if (userfs_find(norm) != 0) return -1;
    if (!userfs_parent_exists(norm)) return -1;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (g_userfs[i].used) continue;
        memset(&g_userfs[i], 0, sizeof(g_userfs[i]));
        strcpy(g_userfs[i].name, norm);
        g_userfs[i].type = USERFS_T_DIR;
        g_userfs[i].used = 1;
        userfs_mark_dirty();
        return 0;
    }
    return -1;
}

int userfs_kernel_chdir(const char *path)
{
    userfs_init();
    char norm[USERFS_NAME_MAX];
    int r = userfs_normalize(path ? path : "/", norm);
    if (r < 0) return -1;
    if (r == 1) { strcpy(g_userfs_cwd, "/"); userfs_mark_dirty(); return 0; }
    int slot = userfs_find(norm);
    if (slot <= 0 || g_userfs[slot - 1].type != USERFS_T_DIR) return -1;
    strcpy(g_userfs_cwd, norm);
    userfs_mark_dirty();
    return 0;
}

const char *userfs_kernel_cwd(void)
{
    userfs_init();
    return g_userfs_cwd;
}

int userfs_kernel_isdir(int index)
{
    userfs_init();
    int seen = 0;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (!g_userfs[i].used) continue;
        if (!userfs_in_dir(g_userfs[i].name, g_userfs_cwd)) continue;
        if (seen == index) return g_userfs[i].type == USERFS_T_DIR;
        seen++;
    }
    return 0;
}

/* Convert the CMOS date to a Unix-ish epoch.  Sub-second precision comes
 * from the PIT, so this is only used for clock_gettime(CLOCK_REALTIME). */
static u64 wall_clock_seconds(void)
{
    rtc_time_t t;
    rtc_read(&t);

    int y = (int)t.year;
    int m = (int)t.month;
    int d = (int)t.day;
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned mp = (unsigned)(m + (m > 2 ? -3 : 9));
    unsigned doy = (153u * mp + 2u) / 5u + (unsigned)d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    i64 days = (i64)era * 146097 + (i64)doe - 719468;

    return (u64)(days * 86400 + (i64)t.hour * 3600 +
                 (i64)t.minute * 60 + (i64)t.second);
}

static int kernel_timespec(int clock_id, user_timespec_t *out)
{
    u64 ms = pit_uptime_ms();
    u64 sec;
    u64 nsec = (ms % 1000u) * 1000000u;

    if (clock_id == CLOCK_MONOTONIC) {
        sec = ms / 1000u;
    } else if (clock_id == CLOCK_REALTIME) {
        sec = wall_clock_seconds() + ms / 1000u;
    } else {
        return -22;                     /* -EINVAL */
    }

    out->tv_sec = (i64)sec;
    out->tv_nsec = (i64)nsec;
    return 0;
}

/* Small deterministic PRNG seeded from monotonic time.  The guest has no
 * hardware RNG, but this is enough for userspace that needs non-constant
 * bytes (nonces, temporary names, test data). */
static i64 sys_getrandom(u64 buf, u64 len, u64 flags)
{
    static u64 state = 0x243F6A8885A308D3ull;
    user_timespec_t ts;

    if (flags != 0) return -22;             /* -EINVAL */
    if (!len) return 0;
    if (!user_range_ok(buf, len)) return -14; /* -EFAULT */

    if (kernel_timespec(CLOCK_MONOTONIC, &ts) == 0) {
        state ^= (u64)ts.tv_sec << 17;
        state ^= (u64)ts.tv_nsec;
    }
    state ^= pit_ticks() * 0x9E3779B97F4A7C15ull;

    u8 *p = (u8 *)(uintptr_t)buf;
    for (u64 i = 0; i < len; i++) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        p[i] = (u8)(state >> 24);
    }
    return (i64)len;
}

static void copy_uts_field(char *dst, const char *src)
{
    size_t n = strlen(src);
    if (n > 64) {
        n = 64;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static i64 sys_uname(u64 addr)
{
    if (!user_range_ok(addr, sizeof(user_utsname_t))) {
        return -14;                     /* -EFAULT */
    }

    user_utsname_t u;
    memset(&u, 0, sizeof(u));
    copy_uts_field(u.sysname, "PoternX");
    copy_uts_field(u.nodename, "poternx");
    copy_uts_field(u.release, "0.1");
    copy_uts_field(u.version, "PotLoader");
    copy_uts_field(u.machine, "x86_64");
    copy_uts_field(u.domainname, "local");

    memcpy((void *)(uintptr_t)addr, &u, sizeof(u));
    return 0;
}

static i64 sys_brk(u64 addr)
{
    if (addr == 0) {
        return (i64)g_user_brk;
    }
    if (addr < USER_BRK_BASE || addr > g_user_mmap_floor) {
        return (i64)g_user_brk;         /* failure: keep the old break */
    }
    if (addr > g_user_brk) {
        memset((void *)(uintptr_t)g_user_brk, 0, (size_t)(addr - g_user_brk));
    }
    g_user_brk = addr;
    return (i64)g_user_brk;
}

static i64 sys_open(u64 path_addr, u64 flags)
{
    char name[USERFS_NAME_MAX];
    int rc = userfs_copy_name(path_addr, name);
    if (rc < 0) return rc;
    int created = 0;
    int fd = user_fd_alloc();
    if (fd < 0) return -24;
    int oi = user_ofd_alloc();
    if (oi < 0) return -24;
    int slot = userfs_find(name);
    if (rc == 1) slot = -2;
    if (slot == -2 || (slot > 0 && g_userfs[slot - 1].type == USERFS_T_DIR)) {
        if (!(flags & O_DIRECTORY) && (flags & O_ACCMODE) != 0) return -21;
        memset(&g_user_open[oi], 0, sizeof(g_user_open[oi]));
        g_user_open[oi].kind = USER_OFD_FILE;
        g_user_open[oi].file = (slot == -2) ? 0 : slot;
        g_user_open[oi].offset = 0;
        g_user_open[oi].flags = (flags & ~(u64)O_CLOEXEC) | O_DIRECTORY;
        user_fd_attach(fd, oi);
        g_user_files[fd].cloexec = (flags & O_CLOEXEC) != 0;
        return fd;
    }
    if (flags & O_DIRECTORY) return -20;
    if (slot == 0) {
        if (!(flags & O_CREAT)) return -2;
        if (!userfs_parent_exists(name)) return -2;
        for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
            if (!g_userfs[i].used) {
                memset(&g_userfs[i], 0, sizeof(g_userfs[i]));
                strcpy(g_userfs[i].name, name);
                g_userfs[i].type = USERFS_T_FILE;
                g_userfs[i].used = 1;
                slot = (int)i + 1;
                created = 1;
                break;
            }
        }
        if (slot == 0) return -28;
    }
    if ((flags & O_TRUNC) && (flags & O_ACCMODE) != 0) {
        g_userfs[slot - 1].size = 0;
        userfs_mark_dirty();
    } else if (created) {
        userfs_mark_dirty();
    }
    memset(&g_user_open[oi], 0, sizeof(g_user_open[oi]));
    g_user_open[oi].kind = USER_OFD_FILE;
    g_user_open[oi].file = slot;
    g_user_open[oi].offset = (flags & O_APPEND) ? g_userfs[slot - 1].size : 0;
    g_user_open[oi].flags = flags & ~(u64)O_CLOEXEC;
    user_fd_attach(fd, oi);
    g_user_files[fd].cloexec = (flags & O_CLOEXEC) != 0;
    return fd;
}

/* ---------------------------------------------------------------- */
/* Anonymous mmap inside the fixed user window                       */
/* ---------------------------------------------------------------- */

static int user_prot_ok(u64 prot)
{
    return (prot & ~(u64)(PROT_READ | PROT_WRITE | PROT_EXEC)) == 0;
}

/* Write back MAP_SHARED file bytes overlapped by [addr, addr+len). */
static void user_maps_flush(user_proc_t *p, u64 addr, u64 len)
{
    if (!p || p != g_current) return;
    u64 end = addr + len;
    for (int i = 0; i < USER_MAP_MAX; i++) {
        user_map_t *m = &p->maps[i];
        if (!m->used || !m->shared || !(m->prot & PROT_WRITE) ||
            m->file <= 0) continue;
        u64 ms = m->addr, me = m->addr + m->len;
        if (me <= addr || ms >= end) continue;
        u64 s = ms < addr ? addr : ms;
        u64 e = me > end ? end : me;
        userfs_slot_t *slot = &g_userfs[m->file - 1];
        u64 foff = m->off + (s - ms);
        u64 n = e - s;
        if (foff > USERFS_FILE_CAP) continue;
        if (n > USERFS_FILE_CAP - foff) n = USERFS_FILE_CAP - foff;
        if (foff > slot->size) {
            u64 gap = foff - slot->size;
            if (gap > USERFS_FILE_CAP) continue;
            memset(slot->data + slot->size, 0, (size_t)gap);
            slot->size = (u32)(slot->size + gap);
        }
        memcpy(slot->data + foff, (const void *)(uintptr_t)s, (size_t)n);
        if (foff + n > slot->size) slot->size = (u32)(foff + n);
        userfs_mark_dirty();
    }
}

/* Flush and drop map records overlapped by [addr, addr+len). */
static void user_maps_remove(user_proc_t *p, u64 addr, u64 len)
{
    if (!p) return;
    user_maps_flush(p, addr, len);
    u64 end = addr + len;
    for (int i = 0; i < USER_MAP_MAX; i++) {
        user_map_t *m = &p->maps[i];
        if (!m->used) continue;
        u64 ms = m->addr, me = m->addr + m->len;
        if (me <= addr || ms >= end) continue;
        if (ms >= addr && me <= end) {
            memset(m, 0, sizeof(*m));
        } else if (ms < addr && me > end) {
            m->len = addr - ms;              /* tail survives; hole ignored */
        } else if (ms >= addr) {
            u64 cut = end - ms;
            m->addr += cut;
            m->off += cut;
            m->len -= cut;
        } else {
            m->len = addr - ms;
        }
    }
}

static void user_maps_flush_all(user_proc_t *p)
{
    if (!p) return;
    for (int i = 0; i < USER_MAP_MAX; i++) {
        if (p->maps[i].used) {
            user_maps_flush(p, p->maps[i].addr, p->maps[i].len);
        }
    }
    memset(p->maps, 0, sizeof(p->maps));
}

static i64 sys_mmap(u64 addr, u64 len, u64 prot, u64 flags, i64 fd, u64 off)
{
    if (!len || (len + 4095u) < len) return -12;      /* -ENOMEM */
    if (!user_prot_ok(prot)) return -22;              /* -EINVAL */
    if (flags & ~(u64)(MAP_PRIVATE | MAP_SHARED | MAP_FIXED | MAP_ANONYMOUS)) {
        return -22;
    }
    if ((flags & MAP_PRIVATE) && (flags & MAP_SHARED)) return -22;

    int anon = (flags & MAP_ANONYMOUS) != 0;
    user_open_t *file = 0;
    int file_slot = 0;
    if (anon) {
        if (fd != -1 || off != 0) return -22;
    } else {
        if (fd < 0 || fd >= USERFS_MAX_FDS) return -9;   /* -EBADF */
        if (off & 4095ULL) return -22;                   /* -EINVAL */
        file = user_ofd_get((int)fd);
        if (!file || file->kind != USER_OFD_FILE) return -19; /* -ENODEV */
        if (file->file == 0) return -21;                 /* -EISDIR */
        file_slot = file->file;
        if ((flags & MAP_SHARED) && (prot & PROT_WRITE) &&
            (file->flags & O_ACCMODE) == 0) {
            return -13;                                  /* -EACCES */
        }
        if (off > USERFS_FILE_CAP) return -22;
    }

    u64 rounded = (len + 4095u) & ~4095ULL;
    u64 base;

    if (flags & MAP_FIXED) {
        if ((addr & 4095ULL) || addr < g_user_brk ||
            addr > g_user_mmap_floor || rounded > g_user_mmap_floor - addr) {
            return -12;
        }
        base = addr;
        if (base < g_user_mmap_floor) g_user_mmap_floor = base;
    } else {
        if (addr && (addr & 4095ULL)) addr &= ~4095ULL;
        if (g_user_mmap_floor < g_user_brk + rounded) return -12;
        base = g_user_mmap_floor - rounded;
        if (base < g_user_brk) return -12;
        g_user_mmap_floor = base;
    }

    user_map_t *track = 0;
    if (!anon) {
        for (int i = 0; i < USER_MAP_MAX; i++) {
            if (!g_current->maps[i].used) { track = &g_current->maps[i]; break; }
        }
        if (!track) return -12;                          /* -ENOMEM */
    }
    if (flags & MAP_FIXED) {
        user_maps_remove(g_current, base, rounded);
        if (base < g_user_mmap_floor) g_user_mmap_floor = base;
    }

    memset((void *)(uintptr_t)base, 0, (size_t)rounded);
    if (!anon) {
        userfs_slot_t *slot = &g_userfs[file_slot - 1];
        u64 avail = slot->size > off ? slot->size - off : 0;
        u64 n = len < avail ? len : avail;
        if (n) memcpy((void *)(uintptr_t)base, slot->data + off, (size_t)n);
        track->used = 1;
        track->addr = base;
        track->len = rounded;
        track->file = file_slot;
        track->off = off;
        track->shared = (flags & MAP_SHARED) != 0;
        track->prot = (int)prot;
    }
    return (i64)base;
}

static i64 sys_munmap(u64 addr, u64 len)
{
    if (!addr || !len) return -22;                    /* -EINVAL */
    if ((addr & 4095ULL) || (len & 4095ULL)) return -22;
    if (!user_range_ok(addr, len)) return -14;
    user_maps_remove(g_current, addr, len);   /* flushes MAP_SHARED first */
    if (addr + len == g_user_mmap_floor && addr >= g_user_brk) {
        g_user_mmap_floor = addr;                     /* reclaim newest bump */
    }
    return 0;
}

static i64 sys_mprotect(u64 addr, u64 len, u64 prot)
{
    if (!user_prot_ok(prot)) return -22;
    if (addr & 4095ULL) return -22;
    if (!len) return 0;
    if (!user_range_ok(addr, len)) return -14;
    /* The user window is one 2 MiB huge page; permissions are advisory. */
    return 0;
}


static user_sockfd_t *user_socket_slot(u64 fd)
{
    if (!g_current) return 0;
    if (fd < USER_SOCKET_BASE ||
        fd >= USER_SOCKET_BASE + USER_SOCKET_COUNT) return 0;
    user_sockfd_t *slot = &g_current->sockets[fd - USER_SOCKET_BASE];
    return slot->used ? slot : 0;
}

static user_socket_t *user_socket_get(u64 fd)
{
    user_sockfd_t *slot = user_socket_slot(fd);
    if (!slot || slot->sock < 0 || slot->sock >= USER_SOCKET_POOL) return 0;
    user_socket_t *s = &g_sock_pool[slot->sock];
    return s->used ? s : 0;
}

static void user_socket_pool_release(int idx)
{
    if (idx < 0 || idx >= USER_SOCKET_POOL) return;
    user_socket_t *s = &g_sock_pool[idx];
    if (!s->used || s->refs <= 0) return;
    s->refs--;
    if (s->refs > 0) return;
    if (s->type == SOCK_STREAM) net_tcp_close(&s->tcp);
    memset(s, 0, sizeof(*s));
}

static void user_socket_close_slot(int i)
{
    user_sockfd_t *slot = &g_current->sockets[i];
    if (!slot->used) return;
    user_socket_pool_release(slot->sock);
    memset(slot, 0, sizeof(*slot));
    slot->sock = -1;
}

/* Lowest free socket slot whose fd is at or above min_fd, or -1. */
static int user_socket_slot_alloc(int min_fd)
{
    int first = min_fd < USER_SOCKET_BASE ? 0 : min_fd - USER_SOCKET_BASE;
    if (first >= USER_SOCKET_COUNT) return -1;
    for (int i = first; i < USER_SOCKET_COUNT; i++) {
        if (!g_current->sockets[i].used) return i;
    }
    return -1;
}

static int user_parse_sockaddr(u64 addr, u64 addrlen, u8 ip[4], u16 *port)
{
    if (!addr || addrlen < 8 || !user_range_ok(addr, 8)) return -14;
    const u8 *p = (const u8 *)(uintptr_t)addr;
    u16 family = (u16)p[0] | ((u16)p[1] << 8);   /* host-endian */
    if (family != AF_INET) return -22;
    *port = (u16)(((u16)p[2] << 8) | p[3]);
    memcpy(ip, p + 4, 4);
    return 0;
}

static i64 sys_socket(u64 domain, u64 type, u64 protocol)
{
    int cloexec = (type & SOCK_CLOEXEC) != 0;
    int stype = (int)(type & ~(u64)(SOCK_CLOEXEC | SOCK_NONBLOCK));
    if (domain != AF_INET ||
        (stype != SOCK_DGRAM && stype != SOCK_STREAM) || protocol != 0) {
        return -22;                     /* -EINVAL */
    }

    int slot_i = user_socket_slot_alloc(USER_SOCKET_BASE);
    if (slot_i < 0) return -24;         /* -EMFILE */
    int pi = -1;
    for (int i = 0; i < USER_SOCKET_POOL; i++) {
        if (!g_sock_pool[i].used) { pi = i; break; }
    }
    if (pi < 0) return -23;             /* -ENFILE */

    user_socket_t *s = &g_sock_pool[pi];
    memset(s, 0, sizeof(*s));
    s->used = 1;
    s->refs = 1;
    s->domain = AF_INET;
    s->type = stype;
    if (stype == SOCK_STREAM) {
        /* Rotate ephemeral ports across connections: reusing the pool slot
         * of a just-closed socket would reuse its 4-tuple while the peer
         * still holds it in TIME_WAIT, producing an immediate RST. */
        static u16 g_next_tcp_port;
        if (!g_next_tcp_port) {
            g_next_tcp_port = (u16)(USER_TCP_PORT_BASE +
                (__builtin_ia32_rdtsc() % 19000u));
        }
        for (int tries = 0; tries < USER_SOCKET_POOL; tries++) {
            u16 cand = g_next_tcp_port;
            g_next_tcp_port = (u16)(cand == 60000u ? USER_TCP_PORT_BASE
                                                   : cand + 1u);
            int clash = 0;
            for (int k = 0; k < USER_SOCKET_POOL; k++) {
                if (g_sock_pool[k].used && g_sock_pool[k].local_port == cand) {
                    clash = 1; break;
                }
            }
            if (!clash) { s->local_port = cand; break; }
        }
        if (!s->local_port) s->local_port = (u16)(USER_TCP_PORT_BASE + pi);
    } else {
        s->local_port = (u16)(49152u + pi * 11u);
    }
    s->nonblock = (type & SOCK_NONBLOCK) != 0;

    user_sockfd_t *slot = &g_current->sockets[slot_i];
    memset(slot, 0, sizeof(*slot));
    slot->used = 1;
    slot->sock = pi;
    slot->cloexec = cloexec;
    return (i64)(USER_SOCKET_BASE + slot_i);
}

static i64 sys_bind(u64 fd, u64 addr, u64 addrlen)
{
    static const u8 any_ip[4] = { 0, 0, 0, 0 };
    user_socket_t *s = user_socket_get(fd);
    u8 ip[4];
    u16 port;

    if (!s) return -9;                      /* -EBADF */
    if (s->bound || s->connected) return -22; /* -EINVAL */
    int prc = user_parse_sockaddr(addr, addrlen, ip, &port);
    if (prc != 0) return prc;
    if (memcmp(ip, net_config_ip(), 4) != 0 && memcmp(ip, any_ip, 4) != 0) {
        return -99;                         /* -EADDRNOTAVAIL */
    }
    if (port != 0) {
        for (int i = 0; i < USER_SOCKET_POOL; i++) {
            user_socket_t *o = &g_sock_pool[i];
            /* Only allow sharing a port when both sockets opted in with
             * SO_REUSEADDR; the old check tested the new socket twice. */
            if (o->used && o != s && o->type == s->type &&
                o->local_port == port && !(s->reuseaddr && o->reuseaddr)) {
                return -98;                 /* -EADDRINUSE */
            }
        }
        s->local_port = port;
    }
    s->bound = 1;
    return 0;
}

static i64 sys_listen(u64 fd, u64 backlog)
{
    user_socket_t *s = user_socket_get(fd);

    if (!s) return -9;                      /* -EBADF */
    if (s->type != SOCK_STREAM) return -95; /* -EOPNOTSUPP */
    if (s->connected) return -22;           /* -EINVAL */
    s->listening = 1;
    s->bound = 1;
    if (backlog > 128) backlog = 128;
    s->backlog = (int)backlog;
    return 0;
}

static i64 sys_accept_impl(u64 fd, u64 addr, u64 addrlen_ptr, u64 flags)
{
    user_socket_t *ls = user_socket_get(fd);
    u8 pip[4];
    u16 pport = 0;

    if (!ls) return -9;                     /* -EBADF */
    if (flags & ~(u64)(SOCK_CLOEXEC | SOCK_NONBLOCK)) return -22;
    if (!ls->listening || ls->type != SOCK_STREAM) return -22;
    if (addrlen_ptr && !user_range_ok(addrlen_ptr, 4)) return -14;
    if (addr && !user_range_ok(addr, 16)) return -14;

    int nb = ls->nonblock || (flags & SOCK_NONBLOCK);
    if (nb && !net_tcp_listen_pending(ls->local_port)) return -11;

    int slot_i = user_socket_slot_alloc(USER_SOCKET_BASE);
    if (slot_i < 0) return -24;             /* -EMFILE */
    int pi = -1;
    for (int i = 0; i < USER_SOCKET_POOL; i++) {
        if (!g_sock_pool[i].used) { pi = i; break; }
    }
    if (pi < 0) return -23;                 /* -ENFILE */

    user_socket_t *s = &g_sock_pool[pi];
    memset(s, 0, sizeof(*s));
    s->used = 1;                            /* reserve before blocking */
    u32 timeout = nb ? 2000u : (ls->rcv_timeout_ms ? ls->rcv_timeout_ms
                                                   : 30000u);
    if (net_tcp_accept(&s->tcp, ls->local_port, timeout, pip, &pport) != 0) {
        memset(s, 0, sizeof(*s));
        return nb ? -11 : -110;             /* -EAGAIN / -ETIMEDOUT */
    }
    s->refs = 1;
    s->domain = AF_INET;
    s->type = SOCK_STREAM;
    s->local_port = ls->local_port;
    s->bound = 1;
    s->connected = 1;
    s->rcv_timeout_ms = ls->rcv_timeout_ms;
    s->snd_timeout_ms = ls->snd_timeout_ms;
    s->nonblock = (flags & SOCK_NONBLOCK) != 0;
    memcpy(s->peer, pip, 4);
    s->peer_port = pport;

    user_sockfd_t *slot = &g_current->sockets[slot_i];
    memset(slot, 0, sizeof(*slot));
    slot->used = 1;
    slot->sock = pi;
    slot->cloexec = (flags & SOCK_CLOEXEC) != 0;

    if (addr) {
        u8 *p = (u8 *)(uintptr_t)addr;
        memset(p, 0, 16);
        p[0] = AF_INET; p[1] = 0;
        p[2] = (u8)(pport >> 8); p[3] = (u8)pport;
        memcpy(p + 4, pip, 4);
    }
    if (addrlen_ptr) *(u32 *)(uintptr_t)addrlen_ptr = 16;
    return (i64)(USER_SOCKET_BASE + slot_i);
}

static i64 sys_connect(u64 fd, u64 addr, u64 addrlen)
{
    user_socket_t *s = user_socket_get(fd);
    u8 ip[4];
    u16 port;

    if (!s) return -9;
    if (s->listening) return -22;           /* -EINVAL */
    if (s->type == SOCK_STREAM && s->connected) return -106; /* -EISCONN */
    if (user_parse_sockaddr(addr, addrlen, ip, &port) != 0) return -14;
    if (s->type == SOCK_STREAM &&
        net_tcp_connect(&s->tcp, ip, port, s->local_port) != 0) {
        s->so_error = 111;                  /* -ECONNREFUSED */
        return -111;
    }
    memcpy(s->peer, ip, 4);
    s->peer_port = port;
    s->connected = 1;
    s->bound = 1;
    return 0;
}

static i64 sys_sendto(u64 fd, u64 buf, u64 len, u64 flags,
                      u64 addr, u64 addrlen)
{
    user_socket_t *s = user_socket_get(fd);
    u8 ip[4];
    u16 port;
    int rc;

    if (!s) return -9;
    if (flags & ~(u64)(MSG_DONTWAIT_L | MSG_NOSIGNAL_L)) return -22;
    if (!len) return 0;
    if (!user_range_ok(buf, len)) return -14;
    if (s->type == SOCK_STREAM) {
        if (s->listening) return -22;       /* -EINVAL */
        if (!s->connected) return -107;     /* -ENOTCONN */
        return net_tcp_send(&s->tcp,
                            (const void *)(uintptr_t)buf, (u32)len);
    }
    if (len > NET_UDP_MAX_PAYLOAD) return -9;
    if (addr) {
        rc = user_parse_sockaddr(addr, addrlen, ip, &port);
        if (rc != 0) return rc;
    } else if (s->connected) {
        memcpy(ip, s->peer, 4);
        port = s->peer_port;
    } else {
        return -22;                     /* -EDESTADDRREQ */
    }
    return net_udp_send(ip, s->local_port, port,
                        (const void *)(uintptr_t)buf, (u32)len) == 0
           ? (i64)len : -1;
}

static i64 sys_recvfrom(u64 fd, u64 buf, u64 len, u64 flags,
                        u64 addr, u64 addrlen_ptr)
{
    user_socket_t *s = user_socket_get(fd);
    u8 src[4];
    u16 port;
    int rc;

    if (!s) return -9;
    if (!len) return 0;
    if (flags & ~(u64)MSG_DONTWAIT_L) return -22; /* -EINVAL */
    if (!user_range_ok(buf, len)) return -14;
    if (addrlen_ptr && !user_range_ok(addrlen_ptr, 4)) return -14;
    if (addr && !user_range_ok(addr, 8)) return -14;

    int nb = s->nonblock || (flags & MSG_DONTWAIT_L);
    u32 rtimeout = nb ? 100u : (s->rcv_timeout_ms ? s->rcv_timeout_ms
                                                  : 2000u);

    if (s->type == SOCK_STREAM) {
        if (s->listening) return -22;       /* -EINVAL */
        if (!s->connected) return -107;     /* -ENOTCONN */
        if (nb && !net_tcp_ready(&s->tcp)) return -11; /* -EAGAIN */
        i64 n = net_tcp_recv(&s->tcp,
                             (void *)(uintptr_t)buf, (u32)len, rtimeout);
        if (n < 0) return -11;
        if (addr) {
            u8 *p = (u8 *)(uintptr_t)addr;
            p[0] = AF_INET; p[1] = 0;
            p[2] = (u8)(s->peer_port >> 8); p[3] = (u8)s->peer_port;
            memcpy(p + 4, s->peer, 4);
        }
        if (addrlen_ptr) *(u32 *)(uintptr_t)addrlen_ptr = 16;
        return n;
    }

    if (nb && !net_udp_ready(s->local_port,
                             s->connected ? s->peer : 0,
                             s->connected ? s->peer_port : 0)) {
        return -11;                     /* -EAGAIN */
    }
    rc = net_udp_recv(s->local_port,
                      s->connected ? s->peer : 0,
                      s->connected ? s->peer_port : 0,
                      (void *)(uintptr_t)buf, (u32)len,
                      src, &port, rtimeout);
    if (rc < 0) return -11;             /* -EAGAIN */
    if (addr) {
        u8 *p = (u8 *)(uintptr_t)addr;
        p[0] = AF_INET; p[1] = 0;
        p[2] = (u8)(port >> 8); p[3] = (u8)port;
        memcpy(p + 4, src, 4);
    }
    if (addrlen_ptr) *(u32 *)(uintptr_t)addrlen_ptr = 16;
    return rc;
}

static i64 sys_sockname(u64 fd, u64 addr, u64 addrlen_ptr, int want_peer)
{
    user_socket_t *s = user_socket_get(fd);
    u8 *out;
    u16 port;
    const u8 *ip;

    if (!s) return -9;                  /* -EBADF */
    if (!addr || !addrlen_ptr ||
        !user_range_ok(addr, 16) || !user_range_ok(addrlen_ptr, 4)) return -14;
    if (want_peer && !s->connected) return -107; /* -ENOTCONN */

    out = (u8 *)(uintptr_t)addr;
    memset(out, 0, 16);
    out[0] = AF_INET; out[1] = 0;
    port = want_peer ? s->peer_port : s->local_port;
    out[2] = (u8)(port >> 8); out[3] = (u8)port;
    ip = want_peer ? s->peer : net_config_ip();
    memcpy(out + 4, ip, 4);
    *(u32 *)(uintptr_t)addrlen_ptr = 16;
    return 0;
}

static i64 sys_shutdown(u64 fd, u64 how)
{
    user_socket_t *s = user_socket_get(fd);

    if (!s) return -9;                  /* -EBADF */
    if (how > 2) return -22;            /* -EINVAL */
    if (s->type != SOCK_STREAM) return 0; /* UDP half-close is a no-op */
    if (!s->connected) return -107;     /* -ENOTCONN */
    return net_tcp_shutdown(&s->tcp, (int)how) == 0 ? 0 : -1;
}

static i64 sys_setsockopt(u64 fd, u64 level, u64 optname, u64 optval,
                          u64 optlen)
{
    user_socket_t *s = user_socket_get(fd);
    if (!s) return -9;
    if (!optval || !user_range_ok(optval, optlen ? optlen : 4)) return -14;

    if (level == SOL_SOCKET) {
        if (optname == SO_REUSEADDR_L) {
            if (optlen < 4) return -22;
            s->reuseaddr = *(int *)(uintptr_t)optval != 0;
            return 0;
        }
        if (optname == SO_RCVTIMEO_L || optname == SO_SNDTIMEO_L) {
            if (optlen < 16) return -22;
            i64 sec = *(i64 *)(uintptr_t)optval;
            i64 usec = *(i64 *)(uintptr_t)(optval + 8);
            u32 ms = sec > 0 ? (u32)(sec * 1000 + usec / 1000)
                             : (usec > 0 ? (u32)((usec + 999) / 1000) : 0);
            if (optname == SO_RCVTIMEO_L) s->rcv_timeout_ms = ms;
            else s->snd_timeout_ms = ms;
            return 0;
        }
        if (optname == SO_RCVBUF_L || optname == SO_SNDBUF_L) return 0;
        return -92;                         /* -ENOPROTOOPT */
    }
    if (level == IPPROTO_TCP_L) {
        if (optname == TCP_NODELAY_L && s->type == SOCK_STREAM) {
            if (optlen < 4) return -22;
            s->nodelay = *(int *)(uintptr_t)optval != 0;
            return 0;
        }
        return -92;
    }
    return -92;                             /* -ENOPROTOOPT */
}

static i64 sys_getsockopt(u64 fd, u64 level, u64 optname, u64 optval,
                          u64 optlen_ptr)
{
    user_socket_t *s = user_socket_get(fd);
    if (!s) return -9;
    if (!optval || !optlen_ptr || !user_range_ok(optval, 16) ||
        !user_range_ok(optlen_ptr, 4)) return -14;
    u32 cap = *(u32 *)(uintptr_t)optlen_ptr;
    u32 *out_len = (u32 *)(uintptr_t)optlen_ptr;

    if (level == SOL_SOCKET) {
        if (optname == SO_TYPE_L) {
            if (cap < 4) return -22;
            *(int *)(uintptr_t)optval = s->type;
            *out_len = 4;
            return 0;
        }
        if (optname == SO_ERROR_L) {
            if (cap < 4) return -22;
            *(int *)(uintptr_t)optval = s->so_error;
            s->so_error = 0;
            *out_len = 4;
            return 0;
        }
        if (optname == SO_REUSEADDR_L) {
            if (cap < 4) return -22;
            *(int *)(uintptr_t)optval = s->reuseaddr;
            *out_len = 4;
            return 0;
        }
        if (optname == SO_RCVBUF_L || optname == SO_SNDBUF_L) {
            if (cap < 4) return -22;
            *(int *)(uintptr_t)optval = 8192;
            *out_len = 4;
            return 0;
        }
        if (optname == SO_RCVTIMEO_L || optname == SO_SNDTIMEO_L) {
            if (cap < 16) return -22;
            u32 ms = optname == SO_RCVTIMEO_L
                ? (s->rcv_timeout_ms ? s->rcv_timeout_ms : 2000u)
                : s->snd_timeout_ms;
            *(i64 *)(uintptr_t)optval = (i64)(ms / 1000u);
            *(i64 *)(uintptr_t)(optval + 8) = (i64)(ms % 1000u) * 1000;
            *out_len = 16;
            return 0;
        }
        return -92;                         /* -ENOPROTOOPT */
    }
    if (level == IPPROTO_TCP_L) {
        if (optname == TCP_NODELAY_L && s->type == SOCK_STREAM && cap >= 4) {
            *(int *)(uintptr_t)optval = s->nodelay;
            *out_len = 4;
            return 0;
        }
        return -92;
    }
    return -92;
}

static i64 user_console_write(u64 buf, u64 count)
{
    if (!user_range_ok(buf, count)) {
        return -14;                     /* -EFAULT */
    }
    for (u64 i = 0; i < count; i++) {
        console_putc(((const char *)(uintptr_t)buf)[i]);
    }
    return (i64)count;
}

/* Non-blocking pipe transfer of at most the available bytes. Sets *again
 * when no progress is possible right now (empty but writers remain, or
 * full). Vector I/O uses these and never blocks after making progress,
 * which keeps it restart-safe. */
static i64 user_pipe_read_nb(user_pipe_t *pipe, u64 buf, u64 count, int *again)
{
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;
    if (pipe->count == 0) {
        if (pipe->writers == 0) return 0;   /* EOF: no writers left */
        *again = 1;
        return 0;
    }
    u64 n = count < pipe->count ? count : pipe->count;
    u8 *dst = (u8 *)(uintptr_t)buf;
    for (u64 i = 0; i < n; i++) {
        dst[i] = pipe->buf[pipe->head];
        pipe->head = (pipe->head + 1u) % USER_PIPE_CAP;
    }
    pipe->count -= (u32)n;
    proc_wake_all();
    return (i64)n;
}

static i64 user_pipe_write_nb(user_pipe_t *pipe, u64 buf, u64 count, int *again)
{
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;
    if (pipe->readers == 0) {               /* -EPIPE, and SIGPIPE */
        if (g_current) g_current->sig_pending |= (1ULL << (13 - 1));
        return -13;
    }
    u32 space = USER_PIPE_CAP - pipe->count;
    if (space == 0) { *again = 1; return 0; }
    u64 n = count < space ? count : space;
    const u8 *src = (const u8 *)(uintptr_t)buf;
    for (u64 i = 0; i < n; i++) {
        u32 tail = (pipe->head + pipe->count) % USER_PIPE_CAP;
        pipe->buf[tail] = src[i];
        pipe->count++;
    }
    proc_wake_all();
    return (i64)n;
}

static i64 user_pipe_read(user_pipe_t *pipe, u64 buf, u64 count)
{
    int again = 0;
    i64 n = user_pipe_read_nb(pipe, buf, count, &again);
    if (again) user_block_current();        /* restarted when data arrives */
    return n;
}

static i64 user_pipe_write(user_pipe_t *pipe, u64 buf, u64 count)
{
    if (count == 0 || !user_range_ok(buf, count)) {
        return count == 0 ? 0 : -14;
    }
    if (pipe->readers == 0) {               /* -EPIPE, and SIGPIPE */
        if (g_current) g_current->sig_pending |= (1ULL << (13 - 1));
        return -13;
    }
    u32 space = USER_PIPE_CAP - pipe->count;
    if (space == 0 || (count <= USER_PIPE_CAP && space < count)) {
        user_block_current();               /* restarted when space appears */
    }
    int again = 0;
    return user_pipe_write_nb(pipe, buf, count, &again);
}

static i64 sys_pipe_impl(u64 fds_addr, int cloexec)
{
    if (!user_range_ok(fds_addr, sizeof(int) * 2)) return -14;

    int pi = -1;
    for (int i = 0; i < USER_PIPE_MAX; i++) {
        if (!g_user_pipes[i].used) { pi = i; break; }
    }
    if (pi < 0) return -23;                 /* -ENFILE */

    int rfd = user_fd_alloc();
    if (rfd < 0) return -24;                /* -EMFILE */
    g_user_files[rfd].used = 1;
    int wfd = user_fd_alloc();
    if (wfd < 0) { g_user_files[rfd].used = 0; return -24; }
    g_user_files[wfd].used = 1;

    int ofdr = user_ofd_alloc();
    if (ofdr < 0) { g_user_files[rfd].used = 0; g_user_files[wfd].used = 0; return -24; }
    g_user_open[ofdr].used = 1;
    g_user_open[ofdr].refs = 1;
    int ofdw = user_ofd_alloc();
    if (ofdw < 0) {
        memset(&g_user_open[ofdr], 0, sizeof(g_user_open[ofdr]));
        g_user_files[rfd].used = 0;
        g_user_files[wfd].used = 0;
        return -24;
    }
    g_user_open[ofdw].used = 1;
    g_user_open[ofdw].refs = 1;

    user_pipe_t *pipe = &g_user_pipes[pi];
    memset(pipe, 0, sizeof(*pipe));
    pipe->used = 1;
    pipe->readers = 1;
    pipe->writers = 1;

    g_user_open[ofdr].kind = USER_OFD_PIPE_R;
    g_user_open[ofdr].pipe = pi;
    g_user_open[ofdw].kind = USER_OFD_PIPE_W;
    g_user_open[ofdw].pipe = pi;
    g_user_files[rfd].ofd = ofdr;
    g_user_files[wfd].ofd = ofdw;
    g_user_files[rfd].cloexec = cloexec;
    g_user_files[wfd].cloexec = cloexec;

    int out[2] = { rfd, wfd };
    memcpy((void *)(uintptr_t)fds_addr, out, sizeof(out));
    return 0;
}

static i64 sys_pipe(u64 fds_addr)
{
    return sys_pipe_impl(fds_addr, 0);
}

static i64 sys_pipe2(u64 fds_addr, u64 flags)
{
    if (flags & ~(u64)(O_CLOEXEC | O_NONBLOCK)) return -22; /* -EINVAL */
    /* O_NONBLOCK is accepted but pipes stay blocking in this model. */
    return sys_pipe_impl(fds_addr, (flags & O_CLOEXEC) != 0);
}

/* Regular-file read at the description offset; advances it. */
static i64 user_file_read(user_open_t *file, u64 buf, u64 count)
{
    if (file->file == 0) return -21;                /* -EISDIR */
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;     /* -EFAULT */

    userfs_slot_t *slot = &g_userfs[file->file - 1];
    u64 remaining = slot->size > file->offset ? slot->size - file->offset : 0;
    u64 n = count < remaining ? count : remaining;
    if (n != 0) {
        memcpy((void *)(uintptr_t)buf, slot->data + file->offset, (size_t)n);
        file->offset += n;
    }
    return (i64)n;
}

/* Regular-file write at the description offset; O_APPEND seeks to EOF. */
static i64 user_file_write(user_open_t *file, u64 buf, u64 count)
{
    if (file->file == 0) return -21;                /* -EISDIR */
    if ((file->flags & O_ACCMODE) == 0) return -13; /* -EBADF/EACCES */
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;     /* -EFAULT */

    userfs_slot_t *slot = &g_userfs[file->file - 1];
    if (file->flags & O_APPEND) file->offset = slot->size;
    if (file->offset > USERFS_FILE_CAP) return -22; /* -EINVAL */
    u64 room = USERFS_FILE_CAP - file->offset;
    u64 n = count < room ? count : room;
    if (n == 0) return -28;                         /* -ENOSPC */
    if (file->offset > slot->size) {
        u64 gap = file->offset - slot->size;
        memset(slot->data + slot->size, 0, (size_t)gap);
    }
    memcpy(slot->data + file->offset, (const void *)(uintptr_t)buf, (size_t)n);
    if (file->offset + n > slot->size) {
        slot->size = (u32)(file->offset + n);
    }
    file->offset += n;
    userfs_mark_dirty();
    return (i64)n;
}

static i64 sys_read(u64 fd, u64 buf, u64 count)
{
    if (fd == 0 && !g_user_files[0].used) {
        return 0;                       /* default stdin is EOF for now */
    }
    if (user_socket_get(fd)) {
        return sys_recvfrom(fd, buf, count, 0, 0, 0);
    }
    if (fd >= USERFS_MAX_FDS) {
        return -9;                      /* -EBADF */
    }
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) {
        return -9;                      /* -EBADF */
    }
    if (file->kind == USER_OFD_STDIO) {
        return file->stdio == 0 ? 0 : -9;
    }
    if (file->kind == USER_OFD_PIPE_R) {
        user_pipe_t *pipe = &g_user_pipes[file->pipe];
        return pipe->used ? user_pipe_read(pipe, buf, count) : -9;
    }
    if (file->kind == USER_OFD_PIPE_W) {
        return -9;
    }
    return user_file_read(file, buf, count);
}

static i64 sys_write(u64 fd, u64 buf, u64 count)
{
    if ((fd == 1 || fd == 2) && !g_user_files[fd].used) {
        return user_console_write(buf, count);
    }
    if (user_socket_get(fd)) {
        return sys_sendto(fd, buf, count, 0, 0, 0);
    }
    if (fd >= USERFS_MAX_FDS) {
        return -9;                      /* -EBADF */
    }

    user_open_t *file = user_ofd_get((int)fd);
    if (!file) {
        return -9;                      /* -EBADF */
    }
    if (file->kind == USER_OFD_STDIO) {
        if (file->stdio == 1 || file->stdio == 2) {
            return user_console_write(buf, count);
        }
        return -9;
    }
    if (file->kind == USER_OFD_PIPE_W) {
        user_pipe_t *pipe = &g_user_pipes[file->pipe];
        return pipe->used ? user_pipe_write(pipe, buf, count) : -9;
    }
    if (file->kind == USER_OFD_PIPE_R) {
        return -9;
    }
    return user_file_write(file, buf, count);
}

static i64 sys_lseek(u64 fd, i64 offset, u64 whence)
{
    if (fd >= USERFS_MAX_FDS) {
        return -9;                      /* -EBADF */
    }
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) {
        return -9;                      /* -EBADF */
    }
    if (file->kind == USER_OFD_STDIO) {
        return -29;                     /* -ESPIPE */
    }
    if (file->kind == USER_OFD_PIPE_R || file->kind == USER_OFD_PIPE_W) {
        return -29;                     /* -ESPIPE */
    }
    if (file->file == 0) {
        return -21;                     /* -EISDIR */
    }

    i64 base;
    if (whence == SEEK_SET) {
        base = 0;
    } else if (whence == SEEK_CUR) {
        base = (i64)file->offset;
    } else if (whence == SEEK_END) {
        base = (i64)g_userfs[file->file - 1].size;
    } else {
        return -22;                     /* -EINVAL */
    }

    i64 next = base + offset;
    if (next < 0 || next > USERFS_FILE_CAP) {
        return -22;                     /* -EINVAL */
    }
    file->offset = (u64)next;
    return next;
}

static i64 sys_getdents64(u64 fd, u64 buf, u64 count)
{
    if (fd >= USERFS_MAX_FDS) return -9;
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) return -9;
    if (file->kind == USER_OFD_STDIO) return -20;
    int is_root = (file->file == 0);
    const char *dir_path = "/";
    if (!is_root) {
        if (file->file < 0 || (u32)(file->file - 1) >= USERFS_MAX_FILES) return -9;
        if (g_userfs[file->file - 1].type != USERFS_T_DIR) return -20;
        dir_path = g_userfs[file->file - 1].name;
    }
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;
    u8 rec[96];
    u64 used = 0;
    while (1) {
        u64 idx = file->offset;
        const char *name = NULL; u8 type = 0; int slot_idx = -1;
        if (idx == 0) { name = "."; type = 4; }
        else if (idx == 1) { name = ".."; type = 4; }
        else {
            u32 seen = 0; u32 want = (u32)(idx - 2);
            for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
                if (!g_userfs[i].used) continue;
                if (!userfs_in_dir(g_userfs[i].name, dir_path)) continue;
                if (seen == want) { name = userfs_basename_ptr(g_userfs[i].name); type = (g_userfs[i].type == USERFS_T_DIR) ? 4 : 8; slot_idx = (int)i; break; }
                seen++;
            }
            if (!name) break;
        }
        u64 name_len = strlen(name);
        u64 reclen = (19 + name_len + 1 + 7) & ~7ULL;
        if (used + reclen > count) break;
        memset(rec, 0, sizeof(rec));
        u64 ino = (slot_idx >= 0) ? (u64)(slot_idx + 1) : (idx + 1);
        i64 off = (i64)(idx + 1);
        u16 len16 = (u16)reclen;
        memcpy(rec, &ino, sizeof(ino)); memcpy(rec + 8, &off, sizeof(off)); memcpy(rec + 16, &len16, sizeof(len16));
        rec[18] = type; memcpy(rec + 19, name, name_len + 1);
        memcpy((void *)(uintptr_t)(buf + used), rec, (size_t)reclen);
        used += reclen; file->offset = idx + 1;
    }
    return (i64)used;
}

static i64 sys_close(u64 fd)
{
    if (user_socket_slot(fd)) {
        user_socket_close_slot((int)fd - USER_SOCKET_BASE);
        return 0;
    }
    if (fd >= USERFS_MAX_FDS) {
        return -9;                      /* -EBADF */
    }
    if (fd < 3 && !g_user_files[fd].used) {
        return 0;                       /* default stdio cannot be closed */
    }
    if (!g_user_files[fd].used) {
        return -9;                      /* -EBADF */
    }
    user_fd_release((int)fd);
    return 0;
}

/* ---------------------------------------------------------------- */
/* readv/writev, pread64/pwrite64, fcntl (ABI batch 4).              */
/* Bulk and positioned I/O cover regular files and stdio only: pipes */
/* block, and a blocked syscall restarts from its first byte, so a   */
/* multi-segment transfer must stay non-blocking to be restart-safe. */
/* ---------------------------------------------------------------- */

#define USER_IOV_MAX 64

/* Copy and pre-validate the iovec array; returns the count or -errno. */
static i64 user_iov_copy(u64 iov_addr, u64 iovcnt, user_iovec_t *iov)
{
    if (iovcnt == 0) return 0;
    if (iovcnt > USER_IOV_MAX) return -22;          /* -EINVAL */
    if (!user_range_ok(iov_addr, iovcnt * sizeof(user_iovec_t))) return -14;
    memcpy(iov, (const void *)(uintptr_t)iov_addr,
           (size_t)(iovcnt * sizeof(user_iovec_t)));
    for (u64 i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len &&
            !user_range_ok(iov[i].iov_base, iov[i].iov_len)) {
            return -14;                             /* -EFAULT before any I/O */
        }
    }
    return (i64)iovcnt;
}

static i64 user_writev_console(user_iovec_t *iov, i64 cnt)
{
    u64 total = 0;
    for (i64 i = 0; i < cnt; i++) {
        if (iov[i].iov_len == 0) continue;
        i64 n = user_console_write(iov[i].iov_base, iov[i].iov_len);
        if (n < 0) return total ? (i64)total : n;
        total += (u64)n;
    }
    return (i64)total;
}

static i64 sys_readv(u64 fd, u64 iov_addr, u64 iovcnt)
{
    user_iovec_t iov[USER_IOV_MAX];
    i64 cnt = user_iov_copy(iov_addr, iovcnt, iov);
    if (cnt < 0) return cnt;
    if (cnt == 0) return 0;
    if (user_socket_get(fd)) return -22;            /* sockets use recvmsg */

    if (fd == 0 && !g_user_files[0].used) return 0; /* default stdin: EOF */
    if (fd >= USERFS_MAX_FDS) return -9;
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) return -9;
    if (file->kind == USER_OFD_STDIO) return file->stdio == 0 ? 0 : -9;
    if (file->kind == USER_OFD_PIPE_W) return -9;
    if (file->kind == USER_OFD_PIPE_R) {
        /* Never block after progress: return a short count instead, so a
         * restarted syscall cannot re-read earlier segments. */
        user_pipe_t *pipe = &g_user_pipes[file->pipe];
        if (!pipe->used) return -9;
        u64 total = 0;
        for (i64 i = 0; i < cnt; i++) {
            if (iov[i].iov_len == 0) continue;
            int again = 0;
            i64 n = user_pipe_read_nb(pipe, iov[i].iov_base,
                                      iov[i].iov_len, &again);
            if (n < 0) return total ? (i64)total : n;
            if (again) {
                if (total) return (i64)total;
                user_block_current();       /* nothing consumed yet */
            }
            if (n == 0) break;              /* EOF */
            total += (u64)n;
            if ((u64)n < iov[i].iov_len) break;
        }
        return (i64)total;
    }
    if (file->kind != USER_OFD_FILE) return -22;
    if (file->file == 0) return -21;                /* -EISDIR */

    u64 total = 0;
    for (i64 i = 0; i < cnt; i++) {
        if (iov[i].iov_len == 0) continue;
        i64 n = user_file_read(file, iov[i].iov_base, iov[i].iov_len);
        if (n < 0) return total ? (i64)total : n;
        total += (u64)n;
        if ((u64)n < iov[i].iov_len) break;         /* EOF */
    }
    return (i64)total;
}

static i64 sys_writev(u64 fd, u64 iov_addr, u64 iovcnt)
{
    user_iovec_t iov[USER_IOV_MAX];
    i64 cnt = user_iov_copy(iov_addr, iovcnt, iov);
    if (cnt < 0) return cnt;
    if (cnt == 0) return 0;
    if (user_socket_get(fd)) return -22;            /* sockets use sendmsg */

    if ((fd == 1 || fd == 2) && !g_user_files[fd].used) {
        return user_writev_console(iov, cnt);
    }
    if (fd >= USERFS_MAX_FDS) return -9;
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) return -9;
    if (file->kind == USER_OFD_STDIO) {
        if (file->stdio == 1 || file->stdio == 2) {
            return user_writev_console(iov, cnt);
        }
        return -9;
    }
    if (file->kind == USER_OFD_PIPE_R) return -9;
    if (file->kind == USER_OFD_PIPE_W) {
        user_pipe_t *pipe = &g_user_pipes[file->pipe];
        if (!pipe->used) return -9;
        u64 req = 0;
        for (i64 i = 0; i < cnt; i++) req += iov[i].iov_len;
        if (pipe->readers == 0) {                   /* -EPIPE, and SIGPIPE */
            if (g_current) g_current->sig_pending |= (1ULL << (13 - 1));
            return -13;
        }
        /* Small vector writes are all-or-block, like write(): block before
         * writing anything (restart-safe), never mid-vector. */
        if (req <= USER_PIPE_CAP &&
            (u64)(USER_PIPE_CAP - pipe->count) < req) {
            user_block_current();
        }
        u64 total = 0;
        for (i64 i = 0; i < cnt; i++) {
            if (iov[i].iov_len == 0) continue;
            int again = 0;
            i64 n = user_pipe_write_nb(pipe, iov[i].iov_base,
                                       iov[i].iov_len, &again);
            if (n < 0) return total ? (i64)total : n;
            if (again) {
                if (total) return (i64)total;
                user_block_current();       /* nothing written yet */
            }
            total += (u64)n;
            if ((u64)n < iov[i].iov_len) break;
        }
        return (i64)total;
    }
    if (file->kind != USER_OFD_FILE) return -22;
    if (file->file == 0) return -21;                /* -EISDIR */

    u64 total = 0;
    for (i64 i = 0; i < cnt; i++) {
        if (iov[i].iov_len == 0) continue;
        i64 n = user_file_write(file, iov[i].iov_base, iov[i].iov_len);
        if (n < 0) return total ? (i64)total : n;
        total += (u64)n;
        if ((u64)n < iov[i].iov_len) break;         /* short write (ENOSPC) */
    }
    return (i64)total;
}

static i64 sys_pread64(u64 fd, u64 buf, u64 count, i64 pos)
{
    if (user_socket_slot(fd)) return -29;           /* -ESPIPE */
    if (fd >= USERFS_MAX_FDS) return -9;
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) return -9;
    if (file->kind != USER_OFD_FILE) return -29;    /* -ESPIPE */
    if (file->file == 0) return -21;                /* -EISDIR */
    if (pos < 0) return -22;                        /* -EINVAL */
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;
    if ((u64)pos > USERFS_FILE_CAP) return 0;       /* beyond EOF */

    u64 saved = file->offset;
    file->offset = (u64)pos;
    i64 n = user_file_read(file, buf, count);
    file->offset = saved;
    return n;
}

static i64 sys_pwrite64(u64 fd, u64 buf, u64 count, i64 pos)
{
    if (user_socket_slot(fd)) return -29;           /* -ESPIPE */
    if (fd >= USERFS_MAX_FDS) return -9;
    user_open_t *file = user_ofd_get((int)fd);
    if (!file) return -9;
    if (file->kind != USER_OFD_FILE) return -29;    /* -ESPIPE */
    if (file->file == 0) return -21;                /* -EISDIR */
    if (pos < 0) return -22;                        /* -EINVAL */
    if (count == 0) return 0;
    if (!user_range_ok(buf, count)) return -14;
    if ((u64)pos > USERFS_FILE_CAP) return -28;     /* -ENOSPC */

    u64 saved = file->offset;
    file->offset = (u64)pos;
    i64 n = user_file_write(file, buf, count);      /* O_APPEND seeks to EOF */
    file->offset = saved;
    return n;
}

static i64 sys_fcntl(u64 fd, u64 cmd, u64 arg)
{
    int is_sock = (fd >= USER_SOCKET_BASE &&
                   fd < USER_SOCKET_BASE + USER_SOCKET_COUNT);
    int is_file = fd < USERFS_MAX_FDS;

    switch (cmd) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC: {
        int cloexec = (cmd == F_DUPFD_CLOEXEC);
        if (is_sock) {
            user_sockfd_t *src = user_socket_slot(fd);
            if (!src) return -9;
            int want = (int)arg;
            int si = user_socket_slot_alloc(
                want < USER_SOCKET_BASE ? USER_SOCKET_BASE : want);
            if (si < 0) return -24;                 /* -EMFILE */
            user_sockfd_t *dst = &g_current->sockets[si];
            int pool_idx = src->sock;
            memset(dst, 0, sizeof(*dst));
            dst->used = 1;
            dst->sock = pool_idx;
            dst->cloexec = cloexec;
            g_sock_pool[pool_idx].refs++;
            return (i64)(USER_SOCKET_BASE + si);
        }
        if (!is_file) return -9;
        int min_fd = (int)arg;
        if (fd < 3 && !g_user_files[fd].used) {
            int nf = user_fd_alloc_from(min_fd);
            if (nf < 0) return -24;
            int oi = user_ofd_alloc();
            if (oi < 0) return -24;
            memset(&g_user_open[oi], 0, sizeof(g_user_open[oi]));
            g_user_open[oi].kind = USER_OFD_STDIO;
            g_user_open[oi].stdio = (int)fd;
            user_fd_attach(nf, oi);
            g_user_files[nf].cloexec = cloexec;
            return nf;
        }
        user_open_t *src = user_ofd_get((int)fd);
        if (!src) return -9;
        int nf = user_fd_alloc_from(min_fd);
        if (nf < 0) return -24;
        int oi = g_user_files[fd].ofd;
        g_user_open[oi].refs++;
        g_user_files[nf].used = 1;
        g_user_files[nf].ofd = oi;
        g_user_files[nf].cloexec = cloexec;
        return nf;
    }
    case F_GETFD:
        if (is_sock) {
            user_sockfd_t *s = user_socket_slot(fd);
            if (!s) return -9;
            return s->cloexec ? FD_CLOEXEC : 0;
        }
        if (!is_file) return -9;
        if (fd < 3 && !g_user_files[fd].used) return 0;
        if (!g_user_files[fd].used) return -9;
        return g_user_files[fd].cloexec ? FD_CLOEXEC : 0;
    case F_SETFD:
        if (is_sock) {
            user_sockfd_t *s = user_socket_slot(fd);
            if (!s) return -9;
            s->cloexec = (arg & FD_CLOEXEC) != 0;
            return 0;
        }
        if (!is_file) return -9;
        if (fd < 3 && !g_user_files[fd].used) return 0;
        if (!g_user_files[fd].used) return -9;
        g_user_files[fd].cloexec = (arg & FD_CLOEXEC) != 0;
        return 0;
    case F_GETFL: {
        if (is_sock) {
            user_socket_t *s = user_socket_get(fd);
            if (!s) return -9;
            return O_RDWR | (s->nonblock ? O_NONBLOCK : 0);
        }
        if (!is_file) return -9;
        if (fd < 3 && !g_user_files[fd].used) {
            return fd == 0 ? O_RDONLY : O_WRONLY;
        }
        user_open_t *o = user_ofd_get((int)fd);
        if (!o) return -9;
        if (o->kind == USER_OFD_STDIO) return o->stdio == 0 ? O_RDONLY : O_WRONLY;
        if (o->kind == USER_OFD_PIPE_R) return O_RDONLY;
        if (o->kind == USER_OFD_PIPE_W) return O_WRONLY;
        return (i64)(o->flags & (O_ACCMODE | O_APPEND | O_NONBLOCK | O_DIRECTORY));
    }
    case F_SETFL: {
        if (is_sock) {
            user_socket_t *s = user_socket_get(fd);
            if (!s) return -9;
            s->nonblock = (arg & O_NONBLOCK) != 0;
            return 0;
        }
        if (!is_file) return -9;
        if (fd < 3 && !g_user_files[fd].used) return 0;
        user_open_t *o = user_ofd_get((int)fd);
        if (!o) return -9;
        if (o->kind == USER_OFD_FILE) {
            o->flags = (o->flags & ~(u64)(O_APPEND | O_NONBLOCK)) |
                       (arg & (O_APPEND | O_NONBLOCK));
        }
        return 0;
    }
    default:
        return -22;                                 /* -EINVAL */
    }
}

typedef struct {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 pad0;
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

static void fill_stat(user_stat_t *st, int slot)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = 1;
    st->st_ino = (u64)(slot > 0 ? slot : 1);
    st->st_nlink = 1;
    st->st_blksize = 512;
    if (slot <= 0) { st->st_mode = 0040755; st->st_size = 0; }
    else {
        userfs_slot_t *f = &g_userfs[slot - 1];
        if (f->type == USERFS_T_DIR) { st->st_mode = 0040755; st->st_size = 0; }
        else { st->st_mode = 0100644; st->st_size = (i64)f->size; st->st_blocks = (f->size + 511) / 512; }
    }
}

static i64 sys_stat(u64 path_addr, u64 st_addr)
{
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (!user_range_ok(st_addr, sizeof(user_stat_t))) return -14;
    user_stat_t st;
    if (is_root == 1) {
        fill_stat(&st, 0);
    } else {
        int slot = userfs_find(name);
        if (slot <= 0) return -2; /* -ENOENT */
        fill_stat(&st, slot);
    }
    memcpy((void *)(uintptr_t)st_addr, &st, sizeof(st));
    return 0;
}

static i64 sys_fstat(u64 fd, u64 st_addr)
{
    if (!user_range_ok(st_addr, sizeof(user_stat_t))) return -14;
    user_stat_t st;
    user_open_t *file = (fd < USERFS_MAX_FDS) ? user_ofd_get((int)fd) : 0;
    if (file && file->kind == USER_OFD_FILE && file->file != 0) {
        fill_stat(&st, file->file);
    } else if (file || fd == 0 || fd == 1 || fd == 2) {
        memset(&st, 0, sizeof(st));
        st.st_mode = 0020660; /* chrdev or directory stream */
        st.st_nlink = 1;
        st.st_blksize = 512;
        if (file && file->kind == USER_OFD_FILE && file->file == 0) {
            st.st_mode = 0040755;
        }
    } else {
        return -9;
    }
    memcpy((void *)(uintptr_t)st_addr, &st, sizeof(st));
    return 0;
}

static i64 sys_unlink(u64 path_addr)
{
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (is_root == 1) return -21;
    int slot = userfs_find(name);
    if (slot <= 0) return -2;
    if (g_userfs[slot - 1].type == USERFS_T_DIR) return -21;
    memset(&g_userfs[slot - 1], 0, sizeof(g_userfs[slot - 1]));
    user_fd_drop_slot(slot);
    userfs_mark_dirty();
    return 0;
}

static i64 sys_rmdir(u64 path_addr)
{
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (is_root == 1) return -16;
    int slot = userfs_find(name);
    if (slot <= 0) return -2;
    if (g_userfs[slot - 1].type != USERFS_T_DIR) return -20;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (!g_userfs[i].used) continue;
        if (userfs_in_dir(g_userfs[i].name, g_userfs[slot - 1].name)) return -39;
    }
    memset(&g_userfs[slot - 1], 0, sizeof(g_userfs[slot - 1]));
    userfs_mark_dirty();
    return 0;
}

static i64 sys_rename(u64 old_addr, u64 new_addr)
{
    char old_name[USERFS_NAME_MAX], new_name[USERFS_NAME_MAX];
    int old_root = userfs_copy_name(old_addr, old_name);
    int new_root = userfs_copy_name(new_addr, new_name);
    if (old_root < 0) return old_root;
    if (new_root < 0) return new_root;
    if (old_root == 1 || new_root == 1) return -16;
    int old_slot = userfs_find(old_name);
    if (old_slot <= 0) return -2;
    if (!userfs_parent_exists(new_name)) return -2;
    int new_slot = userfs_find(new_name);
    if (new_slot > 0 && new_slot != old_slot) {
        if (g_userfs[new_slot - 1].type == USERFS_T_DIR) return -21;
        memset(&g_userfs[new_slot - 1], 0, sizeof(g_userfs[new_slot - 1]));
        user_fd_drop_slot(new_slot);
    }
    char old_norm[USERFS_NAME_MAX]; strcpy(old_norm, g_userfs[old_slot - 1].name);
    strcpy(g_userfs[old_slot - 1].name, new_name);
    if (g_userfs[old_slot - 1].type == USERFS_T_DIR) {
        size_t ol = strlen(old_norm);
        for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
            if (!g_userfs[i].used || (int)i == old_slot - 1) continue;
            if (!strncmp(g_userfs[i].name, old_norm, ol) && g_userfs[i].name[ol] == '/') {
                char moved[USERFS_NAME_MAX]; strcpy(moved, new_name);
                size_t nl = strlen(moved); const char *rest = g_userfs[i].name + ol;
                if (nl + strlen(rest) < USERFS_NAME_MAX) { strcpy(moved + nl, rest); strcpy(g_userfs[i].name, moved); }
            }
        }
    }
    userfs_mark_dirty();
    return 0;
}

static i64 sys_mkdir(u64 path_addr)
{
    userfs_init();
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (is_root == 1) return -17;
    if (userfs_find(name) != 0) return -17;
    if (!userfs_parent_exists(name)) return -2;
    for (u32 i = 0; i < USERFS_MAX_FILES; i++) {
        if (g_userfs[i].used) continue;
        memset(&g_userfs[i], 0, sizeof(g_userfs[i]));
        strcpy(g_userfs[i].name, name);
        g_userfs[i].type = USERFS_T_DIR;
        g_userfs[i].used = 1;
        userfs_mark_dirty();
        return 0;
    }
    return -28;
}

static i64 sys_getcwd(u64 buf, u64 size)
{
    u64 n = strlen(g_userfs_cwd) + 1;
    if (size < n) return -34;
    if (!user_range_ok(buf, n)) return -14;
    memcpy((void *)(uintptr_t)buf, g_userfs_cwd, (size_t)n);
    return (i64)n;
}

static i64 sys_chdir(u64 path_addr)
{
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (is_root == 1) { strcpy(g_userfs_cwd, "/"); userfs_mark_dirty(); return 0; }
    int slot = userfs_find(name);
    if (slot <= 0 || g_userfs[slot - 1].type != USERFS_T_DIR) return -2;
    strcpy(g_userfs_cwd, g_userfs[slot - 1].name);
    userfs_mark_dirty();
    return 0;
}

static i64 sys_access(u64 path_addr)
{
    char name[USERFS_NAME_MAX];
    int is_root = userfs_copy_name(path_addr, name);
    if (is_root < 0) return is_root;
    if (is_root == 1) return 0;
    return userfs_find(name) > 0 ? 0 : -2;
}

static i64 sys_ioctl(u64 fd, u64 req, u64 arg)
{
    if (req == TIOCGWINSZ) {
        user_winsize_t *ws;
        if (fd > 2) return -25;          /* -ENOTTY */
        if (!arg || !user_range_ok(arg, sizeof(*ws))) return -14;
        ws = (user_winsize_t *)(uintptr_t)arg;
        /* VGA text console: fixed 80x25 cells. */
        ws->ws_row = 25;
        ws->ws_col = 80;
        ws->ws_xpixel = 0;
        ws->ws_ypixel = 0;
        return 0;
    }
    if (fd >= USERFS_MAX_FDS) return -9;
    if (fd >= 3 && !g_user_files[fd].used) return -9;
    return -25; /* -ENOTTY */
}

/* ---------------------------------------------------------------- */
/* Descriptor duplication                                            */
/* ---------------------------------------------------------------- */

static i64 sys_dup(u64 oldfd)
{
    if (oldfd >= USER_SOCKET_BASE &&
        oldfd < USER_SOCKET_BASE + USER_SOCKET_COUNT) {
        user_sockfd_t *src = user_socket_slot(oldfd);
        if (!src) return -9;
        int si = user_socket_slot_alloc(USER_SOCKET_BASE);
        if (si < 0) return -24;
        user_sockfd_t *dst = &g_current->sockets[si];
        int pool_idx = src->sock;
        memset(dst, 0, sizeof(*dst));
        dst->used = 1;
        dst->sock = pool_idx;
        dst->cloexec = 0;
        g_sock_pool[pool_idx].refs++;
        return (i64)(USER_SOCKET_BASE + si);
    }
    if (oldfd >= USERFS_MAX_FDS) return -9;
    int nfd = user_fd_alloc();
    if (nfd < 0) return -24;

    if (oldfd < 3 && !g_user_files[oldfd].used) {
        int oi = user_ofd_alloc();
        if (oi < 0) return -24;
        memset(&g_user_open[oi], 0, sizeof(g_user_open[oi]));
        g_user_open[oi].kind = USER_OFD_STDIO;
        g_user_open[oi].stdio = (int)oldfd;
        user_fd_attach(nfd, oi);
        return nfd;
    }

    user_open_t *src = user_ofd_get((int)oldfd);
    if (!src) return -9;
    src->refs++;
    g_user_files[nfd].used = 1;
    g_user_files[nfd].ofd = g_user_files[oldfd].ofd;
    g_user_files[nfd].cloexec = 0;
    return nfd;
}

static i64 sys_dup2(u64 oldfd, u64 newfd)
{
    int old_sock = (oldfd >= USER_SOCKET_BASE &&
                    oldfd < USER_SOCKET_BASE + USER_SOCKET_COUNT);
    int new_sock = (newfd >= USER_SOCKET_BASE &&
                    newfd < USER_SOCKET_BASE + USER_SOCKET_COUNT);

    if (oldfd == newfd) {
        if (old_sock) return user_socket_slot(oldfd) ? (i64)newfd : -9;
        if (oldfd >= USERFS_MAX_FDS) return -9;
        if (oldfd < 3 && !g_user_files[oldfd].used) return (i64)newfd;
        return user_ofd_get((int)oldfd) ? (i64)newfd : -9;
    }

    if (old_sock) {
        if (!new_sock) return -22;      /* cross-class dup unsupported */
        user_sockfd_t *src = user_socket_slot(oldfd);
        if (!src) return -9;
        int si = (int)newfd - USER_SOCKET_BASE;
        int pool_idx = src->sock;
        user_socket_close_slot(si);     /* no-op when the slot is free */
        user_sockfd_t *dst = &g_current->sockets[si];
        memset(dst, 0, sizeof(*dst));
        dst->used = 1;
        dst->sock = pool_idx;
        dst->cloexec = 0;
        g_sock_pool[pool_idx].refs++;
        return (i64)newfd;
    }
    if (new_sock) return -22;           /* file -> socket slot unsupported */
    if (oldfd >= USERFS_MAX_FDS || newfd >= USERFS_MAX_FDS) return -9;

    int src_stdio = -1;
    int src_ofd = -1;
    if (oldfd < 3 && !g_user_files[oldfd].used) {
        src_stdio = (int)oldfd;
    } else {
        user_open_t *src = user_ofd_get((int)oldfd);
        if (!src) return -9;
        src_ofd = g_user_files[oldfd].ofd;
    }

    if (g_user_files[newfd].used) user_fd_release((int)newfd);

    if (src_stdio >= 0) {
        int oi = user_ofd_alloc();
        if (oi < 0) return -24;
        memset(&g_user_open[oi], 0, sizeof(g_user_open[oi]));
        g_user_open[oi].kind = USER_OFD_STDIO;
        g_user_open[oi].stdio = src_stdio;
        user_fd_attach((int)newfd, oi);
    } else {
        g_user_open[src_ofd].refs++;
        g_user_files[newfd].used = 1;
        g_user_files[newfd].ofd = src_ofd;
        g_user_files[newfd].cloexec = 0;
    }
    return (i64)newfd;
}

/* ---------------------------------------------------------------- */
/* poll/select readiness                                             */
/* ---------------------------------------------------------------- */

static u32 user_poll_events(int fd, u32 events)
{
    u32 ready = 0;

    if (fd < 0) return 0;

    user_socket_t *s = user_socket_get((u64)fd);
    if (s) {
        if (s->type == SOCK_STREAM) {
            if (s->listening) {
                if (net_tcp_listen_pending(s->local_port)) ready |= POLLIN;
                return ready & (events | POLLERR | POLLHUP | POLLNVAL);
            }
            if (net_tcp_ready(&s->tcp)) {
                ready |= POLLIN;
                if (!s->tcp.active || s->tcp.fin_pending) ready |= POLLHUP;
            }
            if (s->connected && !s->tcp.write_closed) ready |= POLLOUT;
        } else {
            if (net_udp_ready(s->local_port,
                              s->connected ? s->peer : 0,
                              s->connected ? s->peer_port : 0)) {
                ready |= POLLIN;
            }
            ready |= POLLOUT;
        }
        return ready & (events | POLLERR | POLLHUP | POLLNVAL);
    }

    if (fd < 3 && !g_user_files[fd].used) {
        return ((fd == 0) ? POLLIN : POLLOUT) & events;
    }
    if (fd >= USERFS_MAX_FDS) return POLLNVAL;

    user_open_t *ofd = user_ofd_get(fd);
    if (!ofd) return POLLNVAL;
    if (ofd->kind == USER_OFD_STDIO) {
        ready = (ofd->stdio == 0) ? POLLIN : POLLOUT;
    } else if (ofd->kind == USER_OFD_PIPE_R) {
        user_pipe_t *pipe = &g_user_pipes[ofd->pipe];
        if (pipe->used && (pipe->count > 0 || pipe->writers == 0)) {
            ready |= POLLIN;
        }
        if (pipe->used && pipe->writers == 0) ready |= POLLHUP;
    } else if (ofd->kind == USER_OFD_PIPE_W) {
        user_pipe_t *pipe = &g_user_pipes[ofd->pipe];
        if (pipe->used && (pipe->count < USER_PIPE_CAP || pipe->readers == 0)) {
            ready |= POLLOUT;
        }
        if (pipe->used && pipe->readers == 0) ready |= POLLERR;
    } else {
        ready = POLLIN;
        if (ofd->file != 0 && (ofd->flags & O_ACCMODE) != 0) ready |= POLLOUT;
    }
    return ready & (events | POLLERR | POLLHUP | POLLNVAL);
}

static int user_poll_scan(user_pollfd_t *fds, int n, int timeout_ms)
{
    int budget = timeout_ms < 0 ? 5000 : timeout_ms;

    for (;;) {
        int ready = 0;
        for (int i = 0; i < n; i++) {
            fds[i].revents = (u16)user_poll_events(fds[i].fd, fds[i].events);
            if (fds[i].revents) ready++;
        }
        if (ready > 0 || budget <= 0) return ready;

        u32 slice = (u32)budget < 10u ? (u32)budget : 10u;
        pit_sleep_ms(slice);
        budget -= (int)slice;
    }
}

static i64 sys_poll(u64 fds_addr, u64 nfds, i64 timeout_ms)
{
    user_pollfd_t local[USER_POLL_MAX];

    if (nfds > USER_POLL_MAX) return -22;           /* -EINVAL */
    if (nfds) {
        if (!user_range_ok(fds_addr, nfds * sizeof(user_pollfd_t))) return -14;
        memcpy(local, (const void *)(uintptr_t)fds_addr,
               (size_t)(nfds * sizeof(user_pollfd_t)));
    }

    int ready = user_poll_scan(local, (int)nfds, (int)timeout_ms);
    if (nfds) {
        for (u64 i = 0; i < nfds; i++) {
            user_pollfd_t *p = (user_pollfd_t *)(uintptr_t)
                (fds_addr + i * sizeof(user_pollfd_t));
            p->revents = local[i].revents;
        }
    }
    return ready;
}

static int user_fdset_get(const u8 *set, int fd)
{
    return (set[fd >> 3] >> (fd & 7)) & 1u;
}

static void user_fdset_set(u8 *set, int fd)
{
    set[fd >> 3] |= (u8)(1u << (fd & 7));
}

static i64 sys_select(u64 nfds, u64 readfds, u64 writefds,
                      u64 exceptfds, u64 timeout_addr)
{
    u8 rset[USER_FDSET_BYTES], wset[USER_FDSET_BYTES], eset[USER_FDSET_BYTES];
    u8 rout[USER_FDSET_BYTES], wout[USER_FDSET_BYTES], eout[USER_FDSET_BYTES];
    user_pollfd_t local[USER_POLL_MAX];
    u8 kinds[USER_POLL_MAX];
    int have_r = readfds != 0;
    int have_w = writefds != 0;
    int have_e = exceptfds != 0;
    int timeout_ms = -1;
    int n = 0;

    if (nfds > USER_POLL_MAX) return -22;           /* -EINVAL */
    if (have_r) {
        if (!user_range_ok(readfds, USER_FDSET_BYTES)) return -14;
        memcpy(rset, (const void *)(uintptr_t)readfds, USER_FDSET_BYTES);
    }
    if (have_w) {
        if (!user_range_ok(writefds, USER_FDSET_BYTES)) return -14;
        memcpy(wset, (const void *)(uintptr_t)writefds, USER_FDSET_BYTES);
    }
    if (have_e) {
        if (!user_range_ok(exceptfds, USER_FDSET_BYTES)) return -14;
        memcpy(eset, (const void *)(uintptr_t)exceptfds, USER_FDSET_BYTES);
    }
    if (timeout_addr) {
        if (!user_range_ok(timeout_addr, sizeof(user_timeval_t))) return -14;
        user_timeval_t tv = *(const user_timeval_t *)(uintptr_t)timeout_addr;
        if (tv.tv_sec < 0 || tv.tv_usec < 0) return -22;
        i64 ms = tv.tv_sec * 1000 + tv.tv_usec / 1000;
        if (ms > 60000) ms = 60000;
        timeout_ms = (int)ms;
    }

    for (u64 fd = 0; fd < nfds; fd++) {
        int want_r = have_r && user_fdset_get(rset, (int)fd);
        int want_w = have_w && user_fdset_get(wset, (int)fd);
        int want_e = have_e && user_fdset_get(eset, (int)fd);
        if (!want_r && !want_w && !want_e) continue;
        kinds[n] = (u8)((want_r ? 1 : 0) | (want_w ? 2 : 0) |
                       (want_e ? 4 : 0));
        local[n].fd = (int)fd;
        local[n].events = (u16)((want_r ? POLLIN : 0) |
                                (want_w ? POLLOUT : 0));
        local[n].revents = 0;
        n++;
    }

    int ready = user_poll_scan(local, n, timeout_ms);
    memset(rout, 0, sizeof(rout));
    memset(wout, 0, sizeof(wout));
    memset(eout, 0, sizeof(eout));

    for (int i = 0; i < n; i++) {
        u32 rev = local[i].revents;
        if (rev & POLLNVAL) return -9;              /* -EBADF */
        if ((kinds[i] & 1) && (rev & (POLLIN | POLLHUP | POLLERR))) {
            user_fdset_set(rout, local[i].fd);
        }
        if ((kinds[i] & 2) && (rev & (POLLOUT | POLLHUP | POLLERR))) {
            user_fdset_set(wout, local[i].fd);
        }
        if ((kinds[i] & 4) && (rev & POLLERR)) {
            user_fdset_set(eout, local[i].fd);
        }
    }

    if (have_r) memcpy((void *)(uintptr_t)readfds, rout, USER_FDSET_BYTES);
    if (have_w) memcpy((void *)(uintptr_t)writefds, wout, USER_FDSET_BYTES);
    if (have_e) memcpy((void *)(uintptr_t)exceptfds, eout, USER_FDSET_BYTES);
    return ready;
}

/* ---------------------------------------------------------------- */
/* Identity / TLS / thread registration stubs                        */
/* ---------------------------------------------------------------- */

static i64 sys_arch_prctl(u64 code, u64 addr)
{
    if (code == ARCH_SET_FS) {
        i64 signed_addr = (i64)addr;
        if ((signed_addr >> 47) != 0 && (signed_addr >> 47) != -1) {
            return -22;                 /* non-canonical address */
        }
        g_user_fs_base = addr;
        wrmsr(MSR_FS_BASE, addr);
        return 0;
    }
    if (code == ARCH_GET_FS) {
        if (!user_range_ok(addr, sizeof(u64))) return -14;
        *(u64 *)(uintptr_t)addr = g_user_fs_base;
        return 0;
    }
    return -22;                         /* -EINVAL */
}

static i64 sys_set_tid_address(u64 addr)
{
    if (addr && !user_range_ok(addr, sizeof(int))) return -14;
    g_user_clear_tid = addr;
    return g_current ? g_current->pid : 1;
}

static i64 sys_set_robust_list(u64 head, u64 len)
{
    if (len && !user_range_ok(head, len)) return -14;
    g_user_robust_list = head;
    return 0;
}

/* ---------------------------------------------------------------- */
/* Cooperative processes, fork/exec/wait and the scheduler          */
/* ---------------------------------------------------------------- */

extern u64 g_user_rsp;              /* set by syscall_entry */

static int  load_elf(const u8 *elf, size_t size, u64 *entry_out);
static u64  setup_user_cr3(u64 window_phys, u64 *pt_out);
static u64  setup_user_cr3_cow(user_proc_t *parent, u64 *pt_out);

#define USER_WINDOW_PAGES (USER_WINDOW_SIZE >> 12)
#define USER_WNOHANG 1

#define PTE_FRAME_MASK 0x000FFFFFFFFFF000ULL

/* A frame is shared while any other live process maps it in its window. */
static int proc_frame_shared(u64 frame, user_proc_t *self)
{
    for (int i = 0; i < PROC_MAX; i++) {
        user_proc_t *q = &g_procs[i];
        if (q == self || !q->pt_phys) continue;
        const u64 *pt = (const u64 *)(uintptr_t)q->pt_phys;
        for (u64 j = 0; j < USER_WINDOW_PAGES; j++) {
            if ((pt[j] & PTE_FRAME_MASK) == frame) return 1;
        }
    }
    return 0;
}

static void proc_release_window(user_proc_t *p)
{
    if (p->pt_phys) {
        u64 *pt = (u64 *)(uintptr_t)p->pt_phys;
        for (u64 j = 0; j < USER_WINDOW_PAGES; j++) {
            u64 frame = pt[j] & PTE_FRAME_MASK;
            if (!frame) continue;
            /* the reserved root window is never freed */
            if (frame >= USER_LOAD_BASE &&
                frame < USER_LOAD_BASE + USER_WINDOW_SIZE) continue;
            if (proc_frame_shared(frame, p)) continue;
            pmm_free_page(frame);
        }
        p->pt_phys = 0;
    }
    p->window_phys = 0;
    if (p->cr3) {
        pmm_free_pages(p->cr3, 4);    /* pml4, pdpt, pd, pt (contiguous) */
        p->cr3 = 0;
    }
}

static user_proc_t *proc_pick(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_READY) {
            return &g_procs[i];
        }
    }
    return 0;
}

static void proc_wake_all(void)
{
    for (int i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].state == PROC_BLOCKED) {
            g_procs[i].state = PROC_READY;
        }
    }
}

/* Timer preemption (batch 10): called from the PIT IRQ with the
 * interrupted frame. Only ring-3 execution is preempted — a process in
 * a (possibly blocking) syscall finishes it cooperatively. The frame
 * is swapped in place and the usual iretq resumes the next process;
 * the preempted one keeps its exact RIP (unlike a blocked syscall,
 * which restarts at return_rip - 2). */
void poternx_timer_preempt(regs_t *regs)
{
    user_proc_t *p = g_current;
    if (!p || p->state != PROC_RUNNING) return;
    if ((regs->cs & 3) != 3) return;

    int any_ready = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (&g_procs[i] != p && g_procs[i].state == PROC_READY) {
            any_ready = 1;
            break;
        }
    }
    if (!any_ready) return;

    memcpy(&p->regs, regs, sizeof(p->regs));
    p->user_rsp = regs->rsp;
    p->user_rip = regs->rip;
    p->user_rflags = regs->rflags;
    p->state = PROC_READY;

    user_proc_t *next = 0;
    int pi = (int)(p - g_procs);
    for (int k = 1; k < PROC_MAX; k++) {
        user_proc_t *q = &g_procs[(pi + k) % PROC_MAX];
        if (q->state == PROC_READY) { next = q; break; }
    }
    if (!next) {
        p->state = PROC_RUNNING;
        return;
    }

    next->state = PROC_RUNNING;
    g_current = next;
    write_cr3(next->cr3);
    wrmsr(MSR_FS_BASE, next->fs_base);
    memcpy(regs, &next->regs, sizeof(next->regs));
    regs->rip = next->user_rip;
    regs->rflags = next->user_rflags;
    regs->rsp = next->user_rsp;
    /* cs/ss already hold the user selectors from the interrupted frame */
}

/* Never returns: resumes `next` in ring 3. */
static void proc_switch_to(user_proc_t *next)
{
    g_current = next;
    next->state = PROC_RUNNING;
    write_cr3(next->cr3);
    wrmsr(MSR_FS_BASE, next->fs_base);
    user_resume(&next->regs, next->user_rsp, next->user_rip, next->user_rflags);
}

/* Never returns: saves the current syscall context, then runs a ready task. */
static void user_block_current(void)
{
    user_proc_t *p = g_current;
    syscall_frame_t *f = g_active_frame;

    p->regs = *f;
    p->user_rsp = g_user_rsp;
    p->user_rip = f->rcx - 2;           /* restart the 2-byte SYSCALL */
    p->user_rflags = f->r11;
    p->sig_restart_blocked = 1;       /* resumable via the SYSCALL restart */
    p->state = PROC_BLOCKED;

    user_proc_t *next = proc_pick();
    if (!next) {
        kputs("userland: deadlock, ending session\n");
        g_session_status = 1;
        g_session_done = 1;
        kernel_return();
        for (;;) { __asm__ volatile("hlt"); }
    }
    proc_switch_to(next);
}

static void proc_close_all(user_proc_t *p)
{
    user_maps_flush_all(p);         /* MAP_SHARED writes reach the file */
    for (int fd = 0; fd < USERFS_MAX_FDS; fd++) {
        if (!p->files[fd].used) continue;
        int oi = p->files[fd].ofd;
        if (oi >= 0 && oi < USERFS_MAX_OFDS && g_user_open[oi].used) {
            user_ofd_release(&g_user_open[oi]);
        }
    }
    for (int i = 0; i < USER_SOCKET_COUNT; i++) {
        if (p->sockets[i].used) {
            user_socket_pool_release(p->sockets[i].sock);
            memset(&p->sockets[i], 0, sizeof(p->sockets[i]));
            p->sockets[i].sock = -1;
        }
    }
    memset(p->files, 0, sizeof(p->files));
}

/* Never returns: end the current process and schedule another one. */
static void proc_exit(int status)
{
    user_proc_t *p = g_current;

    proc_close_all(p);
    if (p->clear_tid && user_range_ok(p->clear_tid, sizeof(int))) {
        *(int *)(uintptr_t)p->clear_tid = 0;
    }
    p->exit_status = status & 0xff;
    p->state = PROC_ZOMBIE;
    proc_wake_all();

    if (p->pid == 1) {
        g_session_status = p->exit_status;
        g_session_done = 1;
        for (int i = 0; i < PROC_MAX; i++) {
            user_proc_t *q = &g_procs[i];
            if (q == p || q->state == 0) continue;
            proc_release_window(q);
            memset(q, 0, sizeof(*q));
        }
        kernel_return();
        for (;;) { __asm__ volatile("hlt"); }
    }

    user_proc_t *next = proc_pick();
    if (!next) {
        g_session_status = 1;
        g_session_done = 1;
        kernel_return();
        for (;;) { __asm__ volatile("hlt"); }
    }
    proc_switch_to(next);
}

/* Never returns: terminate the current process by a signal. */
static void proc_die_signal(int signo)
{
    g_current->exit_signal = signo;
    proc_exit(128 + signo);
}

static i64 sys_fork(void)
{
    user_proc_t *parent = g_current;
    user_proc_t *child = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        if (g_procs[i].state == 0) { child = &g_procs[i]; break; }
    }
    if (!child) return -11;             /* -EAGAIN */

    /* Copy-on-write: the child shares the parent's window frames
     * read-only; writes fault a private copy in (poternx_user_fault). */
    u64 cow_pt = 0;
    u64 cr3 = setup_user_cr3_cow(parent, &cow_pt);
    if (!cr3) return -12;               /* -ENOMEM */

    memset(child, 0, sizeof(*child));
    child->pid = g_next_pid++;
    child->ppid = parent->pid;
    child->window_phys = 0;
    child->pt_phys = cow_pt;
    child->cr3 = cr3;
    child->user_rsp = g_user_rsp;
    child->user_rip = g_active_frame->rcx;
    child->user_rflags = g_active_frame->r11;
    child->regs = *g_active_frame;
    child->regs.rax = 0;                /* fork() returns 0 in the child */
    memcpy(child->cwd, parent->cwd, USERFS_NAME_MAX);
    child->brk = parent->brk;
    child->mmap_floor = parent->mmap_floor;
    memcpy(child->maps, parent->maps, sizeof(child->maps));
    /* Signals: dispositions and mask are inherited, pending is cleared. */
    memcpy(child->sig_handlers, parent->sig_handlers,
           sizeof(child->sig_handlers));
    memcpy(child->sig_restorer, parent->sig_restorer,
           sizeof(child->sig_restorer));
    memcpy(child->sig_saflags, parent->sig_saflags,
           sizeof(child->sig_saflags));
    memcpy(child->sig_samask, parent->sig_samask, sizeof(child->sig_samask));
    child->sig_blocked = parent->sig_blocked;
    child->sig_pending = 0;
    child->fs_base = parent->fs_base;
    child->clear_tid = 0;
    child->robust_list = 0;

    for (int fd = 0; fd < USERFS_MAX_FDS; fd++) {
        if (!parent->files[fd].used) continue;
        child->files[fd] = parent->files[fd];
        int oi = child->files[fd].ofd;
        if (oi >= 0 && oi < USERFS_MAX_OFDS && g_user_open[oi].used) {
            g_user_open[oi].refs++;
        }
    }
    /* Sockets are inherited like files: same pool entry, one more ref. */
    for (int i = 0; i < USER_SOCKET_COUNT; i++) {
        if (!parent->sockets[i].used) continue;
        child->sockets[i] = parent->sockets[i];
        int pi = child->sockets[i].sock;
        if (pi >= 0 && pi < USER_SOCKET_POOL && g_sock_pool[pi].used) {
            g_sock_pool[pi].refs++;
        }
    }

    child->state = PROC_READY;
    return child->pid;
}

/* PoternX App Installer: read/write/remove/list files under /apps on the
 * FAT32 volume.  Returns positive byte count for READ/LIST, 1 for EXISTS,
 * 0 for WRITE/REMOVE, or a negative Linux errno. */
static i64 sys_pxal_vfs(i64 op, u64 path_addr, u64 buf_addr, u64 len)
{
    char rel[80];
    u64 slen = 0;
    if (op != PXAL_VFS_LIST && user_strnlen(path_addr, sizeof(rel) - 1, &slen) != 0) {
        return -14;
    }
    char path[96];
    if (op == PXAL_VFS_LIST) {
        strcpy(path, "/apps/db");
    } else {
        if (slen == 0 || slen > sizeof(rel) - 1) return -22;     /* -EINVAL */
        memcpy(rel, (const void *)(uintptr_t)path_addr, (size_t)slen);
        rel[slen] = 0;
        if (rel[0] == '/') return -22;
        for (u64 i = 0; i + 1 < slen; i++) {
            if (rel[i] == '.' && rel[i + 1] == '.') return -22;
        }
        strcpy(path, "/apps/");
        strcpy(path + 6, rel);
    }
    if (op == PXAL_VFS_EXISTS) {
        return fatfs_exists(path);
    }
    if (op == PXAL_VFS_SIZE) {
        int sz = fatfs_size(path);
        return sz < 0 ? -2 : sz;
    }
    if (op == PXAL_VFS_REMOVE) {
        return fatfs_remove(path) == 0 ? 0 : -2;
    }
    if (op == PXAL_VFS_WRITE) {
        if (len == 0 || len > PXAL_VFS_MAX_SIZE || !user_range_ok(buf_addr, len)) {
            return -14;
        }
        char *tmp = (char *)kmalloc((size_t)len);
        if (!tmp) return -12;                       /* -ENOMEM */
        memcpy(tmp, (const void *)(uintptr_t)buf_addr, (size_t)len);
        int rc = fatfs_write(path, tmp, (u32)len);
        kfree(tmp);
        return rc == 0 ? 0 : -5;                    /* -EIO */
    }
    if (len == 0 || len > PXAL_VFS_MAX_SIZE || !user_range_ok(buf_addr, len)) {
        return -14;
    }
    char *tmp = (char *)kmalloc((size_t)len);
    if (!tmp) return -12;
    int n = op == PXAL_VFS_LIST ? fatfs_dir_names(path, tmp, (u32)len)
                                : fatfs_read(path, tmp, (u32)len);
    if (n < 0) {
        kfree(tmp);
        return -2;                                  /* -ENOENT */
    }
    memcpy((void *)(uintptr_t)buf_addr, tmp, (size_t)n);
    kfree(tmp);
    return n;
}

static const struct {
    const char *name;
    const u8   *elf;
    size_t      size;
} g_user_images[] = {
    { "pxal",      pxal_elf,      PXAL_ELF_SIZE },
    { "hello",     hello_elf,     HELLO_ELF_SIZE },
    { "info",      info_elf,      INFO_ELF_SIZE },
    { "heap",      uheap_elf,     UHEAP_ELF_SIZE },
    { "cat",       cat_elf,       CAT_ELF_SIZE },
    { "ls",        ls_elf,        LS_ELF_SIZE },
    { "stat",      ustat_elf,     USTAT_ELF_SIZE },
    { "rm",        urm_elf,       URM_ELF_SIZE },
    { "dir",       udir_elf,      UDIR_ELF_SIZE },
    { "dns",       udns_elf,      UDNS_ELF_SIZE },
    { "http",      uhttp_elf,     UHTTP_ELF_SIZE },
    { "writefile", writefile_elf, WRITEFILE_ELF_SIZE },
    { "abi",       abi_elf,       ABI_ELF_SIZE },
    { "proc",      proc_elf,      PROC_ELF_SIZE },
};

/* Build the Linux initial user stack (argc, argv[], NULL, envp NULL,
 * auxv) so static musl/Rust crt startup can read its arguments and locate
 * the ELF program headers for TLS initialisation. */
static u64 make_user_stack(int argc, const char *const *argv, u64 entry)
{
    u64 sp = USER_STACK_TOP;
    u64 ptrs[24];
    if (argc > 24) argc = 24;

    /* AT_RANDOM: 16 bytes of entropy from the TSC. */
    sp -= 16;
    u64 stamp = __builtin_ia32_rdtsc();
    for (int i = 0; i < 2; i++) {
        stamp ^= stamp >> 17;
        stamp *= 0x2545F4914F6CDD1DULL;
        *(u64 *)(uintptr_t)(sp + i * 8) = stamp;
    }
    u64 rand_ptr = sp;

    for (int i = argc - 1; i >= 0; i--) {
        u32 l = 0;
        while (argv[i][l]) l++;
        sp -= (u64)(l + 1u + 15u) & ~15ULL;
        memcpy((void *)(uintptr_t)sp, argv[i], l + 1);
        ptrs[i] = sp;
    }
    sp &= ~15ULL;

    const elf64_ehdr_t *h = (const elf64_ehdr_t *)(uintptr_t)USER_LOAD_BASE;
    u64 phdr = USER_LOAD_BASE + (h->ident[0] == 0x7F ? h->phoff : 0);
    const u64 aux[][2] = {
        { 6,  4096 },                       /* AT_PAGESZ */
        { 3,  phdr },                       /* AT_PHDR */
        { 4,  h->phentsize ? h->phentsize : 56 }, /* AT_PHENT */
        { 5,  h->phnum },                   /* AT_PHNUM */
        { 7,  0 },                          /* AT_BASE */
        { 8,  0 },                          /* AT_FLAGS */
        { 9,  entry },                      /* AT_ENTRY */
        { 11, 0 }, { 12, 0 }, { 13, 0 }, { 14, 0 }, /* UID/EUID/GID/EGID */
        { 16, 0 },                          /* AT_HWCAP */
        { 17, 100 },                        /* AT_CLKTCK */
        { 25, rand_ptr },                   /* AT_RANDOM */
        { 31, argc > 0 ? ptrs[0] : 0 },     /* AT_EXECFN */
        { 0,  0 },                          /* AT_NULL */
    };
    u64 naux = sizeof(aux) / sizeof(aux[0]);
    u64 nwords = 1 + (u64)argc + 2 + naux * 2;
    if (nwords & 1) sp -= 8;                /* keep final rsp 16-aligned */
    for (u64 i = naux; i-- > 0;) {
        sp -= 16;
        *(u64 *)(uintptr_t)sp = aux[i][0];
        *(u64 *)(uintptr_t)(sp + 8) = aux[i][1];
    }
    sp -= 8; *(u64 *)(uintptr_t)sp = 0;     /* envp[0] */
    sp -= 8; *(u64 *)(uintptr_t)sp = 0;     /* argv[argc] */
    for (int i = argc - 1; i >= 0; i--) {
        sp -= 8;
        *(u64 *)(uintptr_t)sp = ptrs[i];
    }
    sp -= 8; *(u64 *)(uintptr_t)sp = (u64)argc;
    return sp;
}

static i64 sys_execve(u64 path_addr)
{
    char path[USERFS_NAME_MAX];
    u64 len = 0;
    if (user_strnlen(path_addr, sizeof(path), &len) < 0) return -14;
    if (len == 0) return -2;
    memcpy(path, (const void *)(uintptr_t)path_addr, (size_t)len);
    path[len] = 0;

    const char *name = path;
    for (u64 i = 0; i < len; i++) {
        if (path[i] == '/') name = &path[i + 1];
    }

    const u8 *elf = 0;
    size_t elf_size = 0;
    for (u64 i = 0; i < sizeof(g_user_images) / sizeof(g_user_images[0]); i++) {
        if (!strcmp(name, g_user_images[i].name)) {
            elf = g_user_images[i].elf;
            elf_size = g_user_images[i].size;
            break;
        }
    }
    u8 *fat_elf = 0;
    if (!elf) {
        /* An app installed by pxal lives on the FAT volume. */
        char fatpath[96];
        strcpy(fatpath, "/apps/bin/");
        strcpy(fatpath + 10, name);
        fat_elf = (u8 *)kmalloc(1024 * 1024);
        if (fat_elf) {
            int n = fatfs_read(fatpath, (char *)fat_elf, 1024 * 1024);
            if (n > 0) {
                elf = fat_elf;
                elf_size = (size_t)n;
            } else {
                kfree(fat_elf);
                fat_elf = 0;
            }
        }
    }
    if (!elf) return -2;                /* -ENOENT */

    /* Flush shared maps while the old image is still in the window. */
    for (int i = 0; i < USER_MAP_MAX; i++) {
        if (g_current->maps[i].used) {
            user_maps_flush(g_current, g_current->maps[i].addr,
                            g_current->maps[i].len);
        }
    }

    memset((void *)(uintptr_t)USER_LOAD_BASE, 0, USER_WINDOW_SIZE);
    u64 entry = 0;
    int loaded = load_elf(elf, elf_size, &entry);
    if (fat_elf) kfree(fat_elf);
    if (loaded < 0) return -8;                             /* -ENOEXEC */

    /* The old image has been replaced: drop its map records. */
    memset(g_current->maps, 0, sizeof(g_current->maps));

    /* Caught signals reset to SIG_DFL across execve; ignored ones and the
     * blocked mask survive, pending signals are dropped. */
    for (int s = 1; s <= 64; s++) {
        if (g_current->sig_handlers[s] > 1) g_current->sig_handlers[s] = 0;
    }
    g_current->sig_pending = 0;

    /* Close close-on-exec descriptors, like Linux execve(). */
    for (int fd = 0; fd < USERFS_MAX_FDS; fd++) {
        if (g_user_files[fd].used && g_user_files[fd].cloexec) {
            user_fd_release(fd);
        }
    }
    for (int i = 0; i < USER_SOCKET_COUNT; i++) {
        if (g_current->sockets[i].used && g_current->sockets[i].cloexec) {
            user_socket_close_slot(i);
        }
    }

    g_current->brk = USER_BRK_BASE;
    g_current->mmap_floor = USER_BRK_LIMIT;
    g_current->fs_base = 0;
    g_current->clear_tid = 0;
    g_current->robust_list = 0;
    wrmsr(MSR_FS_BASE, 0);
    memset(&g_current->regs, 0, sizeof(g_current->regs));
    user_resume(&g_current->regs, make_user_stack(0, 0, entry), entry, 0x202);
    return 0;                           /* not reached */
}

static i64 sys_wait4(i64 pid, u64 status_addr, u64 options)
{
    if (status_addr && !user_range_ok(status_addr, sizeof(int))) return -14;

    for (;;) {
        int any = 0;
        for (int i = 0; i < PROC_MAX; i++) {
            user_proc_t *c = &g_procs[i];
            if (c->state == 0 || c->ppid != g_current->pid) continue;
            if (pid > 0 && c->pid != pid) continue;
            any = 1;
            if (c->state != PROC_ZOMBIE) continue;

            i64 rpid = c->pid;
            int st = c->exit_status;
            if (status_addr) {
                *(int *)(uintptr_t)status_addr = c->exit_signal
                    ? (c->exit_signal & 0x7f)
                    : ((st & 0xff) << 8);
            }
            proc_release_window(c);
            memset(c, 0, sizeof(*c));
            return rpid;
        }
        if (!any) return -10;           /* -ECHILD */
        if (options & USER_WNOHANG) return 0;
        user_block_current();           /* restarts wait4 when a child exits */
    }
}

/* ------------------------------------------------------------------ */
/* Minimal signals (batch 8)                                           */
/*                                                                     */
/* Delivery happens only on syscall boundaries, in the dispatch       */
/* wrapper: after a syscall returns, and when a blocked syscall is    */
/* restarted (then it aborts with -EINTR). A caught signal runs its   */
/* handler with (signo, siginfo, ucontext) on a frame built on the    */
/* user stack; the handler returns through the SA_RESTORER trampoline */
/* into rt_sigreturn, which restores the interrupted context. There   */
/* is no job control: SIGSTOP/SIGTSTP/SIGTTIN/SIGTTOU are dropped.    */
/* ------------------------------------------------------------------ */

extern u64 g_user_rip;                /* set by syscall_entry */

#define SIG_UNBLOCKABLE ((1ULL << (9 - 1)) | (1ULL << (19 - 1)))
#define SA_RESETHAND_L  0x80000000ULL

typedef struct {                      /* struct kernel_sigaction */
    u64 handler;                      /* 0 = SIG_DFL, 1 = SIG_IGN */
    u64 flags;
    u64 restorer;
    u64 mask;
} user_sigaction_t;

typedef struct {                      /* saved interrupted context */
    u64 regs[15];                     /* syscall_frame_t order (r15..rax) */
    u64 rip;
    u64 rsp;
    u64 rflags;
    u64 mask;
} user_ucontext_t;

static int sig_default_ignored(int signo)
{
    switch (signo) {
    case 17: /* SIGCHLD */
    case 18: /* SIGCONT */
    case 19: /* SIGSTOP (no job control in this kernel) */
    case 20: /* SIGTSTP */
    case 21: /* SIGTTIN */
    case 22: /* SIGTTOU */
    case 23: /* SIGURG */
    case 28: /* SIGWINCH */
        return 1;
    default:
        return 0;
    }
}

static int sig_pick(user_proc_t *p)
{
    u64 avail = (p->sig_pending & ~p->sig_blocked) |
                (p->sig_pending & SIG_UNBLOCKABLE);
    if (!avail) return 0;
    int signo = 1;
    while ((avail & 1ULL) == 0) { avail >>= 1; signo++; }
    return signo;
}

static int sig_deliver_handler(syscall_frame_t *f, int signo, i64 ctx_rax)
{
    user_proc_t *p = g_current;
    u64 handler = p->sig_handlers[signo];

    u64 base = (g_user_rsp - 8u - sizeof(user_ucontext_t) - 128u) & ~15ULL;
    if (!user_range_ok(base, 8u + sizeof(user_ucontext_t) + 128u)) {
        proc_die_signal(11);          /* SIGSEGV: signal frame no fit */
    }
    u64 *ret_slot = (u64 *)(uintptr_t)base;
    *ret_slot = p->sig_restorer[signo];   /* SA_RESTORER trampoline */
    user_ucontext_t *ctx = (user_ucontext_t *)(uintptr_t)(base + 8u);
    u8 *si = (u8 *)ctx + sizeof(*ctx);

    memcpy(ctx->regs, f, sizeof(ctx->regs));
    ctx->regs[14] = (u64)ctx_rax;     /* interrupted syscall result */
    ctx->rip = f->rcx;
    ctx->rsp = g_user_rsp;
    ctx->rflags = f->r11;
    ctx->mask = p->sig_blocked;

    memset(si, 0, 128);
    *(int *)(uintptr_t)si = signo;
    *(int *)(uintptr_t)(si + 8) = -1; /* si_code = SI_USER */
    *(int *)(uintptr_t)(si + 16) = p->sig_sender;

    p->sig_blocked |= (1ULL << (signo - 1)) | p->sig_samask[signo];
    p->sig_blocked &= ~SIG_UNBLOCKABLE;
    if (p->sig_saflags[signo] & SA_RESETHAND_L) {
        p->sig_handlers[signo] = 0;
    }

    f->rdi = (u64)signo;
    f->rsi = (u64)(uintptr_t)si;
    f->rdx = (u64)(uintptr_t)ctx;
    g_user_rsp = base;
    g_user_rip = handler;
    return 1;
}

/* Handle every pending signal that may run now. Returns 1 when a
 * handler frame was installed; default termination never returns. */
static int sig_boundary(syscall_frame_t *f, i64 ctx_rax)
{
    user_proc_t *p = g_current;
    if (!p) return 0;
    for (;;) {
        int signo = sig_pick(p);
        if (!signo) return 0;
        u64 h = p->sig_handlers[signo];
        p->sig_pending &= ~(1ULL << (signo - 1));
        if (signo == 9) proc_die_signal(signo);       /* SIGKILL */
        if (signo == 19) continue;                    /* SIGSTOP: dropped */
        if (h == 1) continue;                         /* SIG_IGN */
        if (h == 0) {
            if (sig_default_ignored(signo)) continue;
            proc_die_signal(signo);
        }
        return sig_deliver_handler(f, signo, ctx_rax);
    }
}

static i64 sys_rt_sigaction(i64 signo, u64 act_addr, u64 old_addr,
                            u64 sigsetsize)
{
    if (signo < 1 || signo > 64) return -22;          /* -EINVAL */
    if (sigsetsize != 8) return -22;
    user_proc_t *p = g_current;
    if (old_addr) {
        if (!user_range_ok(old_addr, sizeof(user_sigaction_t))) return -14;
        user_sigaction_t *o = (user_sigaction_t *)(uintptr_t)old_addr;
        o->handler = p->sig_handlers[signo];
        o->flags = p->sig_saflags[signo];
        o->restorer = p->sig_restorer[signo];
        o->mask = p->sig_blocked;
    }
    if (!act_addr) return 0;
    if (!user_range_ok(act_addr, sizeof(user_sigaction_t))) return -14;
    if (signo == 9 || signo == 19) return 0;          /* cannot be caught */
    const user_sigaction_t *a =
        (const user_sigaction_t *)(uintptr_t)act_addr;
    p->sig_handlers[signo] = a->handler;
    p->sig_saflags[signo] = a->flags;
    p->sig_restorer[signo] = a->restorer;
    p->sig_samask[signo] = a->mask & ~SIG_UNBLOCKABLE;
    return 0;
}

static i64 sys_rt_sigprocmask(i64 how, u64 set_addr, u64 old_addr,
                              u64 sigsetsize)
{
    if (sigsetsize != 8) return -22;
    if (how < 0 || how > 2) return -22;               /* BLOCK/UNBLOCK/SETMASK */
    user_proc_t *p = g_current;
    if (old_addr) {
        if (!user_range_ok(old_addr, sizeof(u64))) return -14;
        *(u64 *)(uintptr_t)old_addr = p->sig_blocked;
    }
    if (set_addr) {
        if (!user_range_ok(set_addr, sizeof(u64))) return -14;
        u64 want = *(const u64 *)(uintptr_t)set_addr;
        u64 cur = p->sig_blocked;
        if (how == 0) cur |= want;
        else if (how == 1) cur &= ~want;
        else cur = want;
        p->sig_blocked = cur & ~SIG_UNBLOCKABLE;
    }
    return 0;
}

static i64 sys_rt_sigreturn(syscall_frame_t *f, u64 ctx_addr)
{
    if (!user_range_ok(ctx_addr, sizeof(user_ucontext_t))) return -14;
    user_ucontext_t *ctx = (user_ucontext_t *)(uintptr_t)ctx_addr;
    memcpy(f, ctx->regs, sizeof(ctx->regs));
    g_user_rsp = ctx->rsp;
    g_user_rip = ctx->rip;
    g_current->sig_blocked = ctx->mask & ~SIG_UNBLOCKABLE;
    g_current->sig_restart_blocked = 0;
    return (i64)ctx->regs[14];
}

static i64 sys_kill(i64 pid, i64 signo)
{
    if (signo < 0 || signo > 64) return -22;          /* -EINVAL */
    int any = 0;
    for (int i = 0; i < PROC_MAX; i++) {
        user_proc_t *t = &g_procs[i];
        if (t->state == 0) continue;
        if (pid > 0 && t->pid != (int)pid) continue;
        if (pid == 0 && t != g_current) continue;     /* no pgrps: self */
        if (pid == -1 && t == g_current) continue;
        any = 1;
        if (signo) {
            t->sig_pending |= 1ULL << (signo - 1);
            t->sig_sender = g_current->pid;
            if (t->state == PROC_BLOCKED) t->state = PROC_READY;
        }
    }
    return any ? 0 : -3;                              /* -ESRCH */
}

static i64 syscall_dispatch_inner(syscall_frame_t *f)
{
    switch (f->rax) {
    case SYS_SOCKET:
        return sys_socket(f->rdi, f->rsi, f->rdx);
    case SYS_CONNECT:
        return sys_connect(f->rdi, f->rsi, f->rdx);
    case SYS_BIND:
        return sys_bind(f->rdi, f->rsi, f->rdx);
    case SYS_LISTEN:
        return sys_listen(f->rdi, f->rsi);
    case SYS_ACCEPT:
        return sys_accept_impl(f->rdi, f->rsi, f->rdx, 0);
    case SYS_ACCEPT4:
        return sys_accept_impl(f->rdi, f->rsi, f->rdx, f->r10);
    case SYS_SETSOCKOPT:
        return sys_setsockopt(f->rdi, f->rsi, f->rdx, f->r10, f->r8);
    case SYS_GETSOCKOPT:
        return sys_getsockopt(f->rdi, f->rsi, f->rdx, f->r10, f->r8);
    case SYS_SENDTO:
        return sys_sendto(f->rdi, f->rsi, f->rdx, f->r10, f->r8, f->r9);
    case 133: /* compatibility alias for legacy baked C ELF */
        return sys_sendto(f->rdi, f->rsi, f->rdx, f->r10, f->r8, f->r9);
    case SYS_SENDMSG:
        /* Linux msghdr: name, namelen, iov, iovlen, control,
         * controllen, flags.  PoternX streams need no destination or
         * ancillary data; UDP uses msg_name when present. */
        {
            u64 mh = f->rsi;
            u32 flags = (u32)f->rdx;
            if (!mh || !user_range_ok(mh, 56)) return -14;
            if (flags & ~(u32)(MSG_DONTWAIT_L | MSG_NOSIGNAL_L)) return -22;
            u64 name = *(u64 *)(uintptr_t)mh;
            u32 namelen = *(u32 *)(uintptr_t)(mh + 8);
            u64 iov_addr = *(u64 *)(uintptr_t)(mh + 16);
            u64 iovlen = *(u64 *)(uintptr_t)(mh + 24);
            if (iovlen == 0 || iovlen > 1024) return -22;
            if (!user_range_ok(iov_addr, iovlen * 16)) return -14;
            if (name && !user_range_ok(name, 8)) return -14;
            i64 total = 0;
            for (u64 i = 0; i < iovlen; i++) {
                u64 base = *(u64 *)(uintptr_t)(iov_addr + i * 16);
                u64 len = *(u64 *)(uintptr_t)(iov_addr + i * 16 + 8);
                if (!len) continue;
                i64 n = sys_sendto(f->rdi, base, len, flags,
                                   name, namelen);
                if (n < 0) return total ? total : n;
                total += n;
                if ((u64)n != len) break;
            }
            return total;
        }
    case SYS_RECVMSG:
        /* Linux msghdr mirrors sendmsg; scatter the payload across iovecs.
         * Later segments must not block after data was already received. */
        {
            u64 mh = f->rsi;
            u32 flags = (u32)f->rdx;
            if (!mh || !user_range_ok(mh, 56)) return -14;
            if (flags & ~(u32)MSG_DONTWAIT_L) return -22;
            u64 iov_addr = *(u64 *)(uintptr_t)(mh + 16);
            u64 iovlen = *(u64 *)(uintptr_t)(mh + 24);
            if (iovlen == 0 || iovlen > 1024) return -22;
            if (!user_range_ok(iov_addr, iovlen * 16)) return -14;
            i64 total = 0;
            for (u64 i = 0; i < iovlen; i++) {
                u64 base = *(u64 *)(uintptr_t)(iov_addr + i * 16);
                u64 len = *(u64 *)(uintptr_t)(iov_addr + i * 16 + 8);
                if (!len) continue;
                u32 call_flags = flags;
                if (i > 0) call_flags |= MSG_DONTWAIT_L;
                i64 n = sys_recvfrom(f->rdi, base, len, call_flags, 0, 0);
                if (n < 0) {
                    if (total > 0 && n == -11) return total;
                    return total ? total : n;
                }
                total += n;
                if ((u64)n != len) break;
            }
            *(u32 *)(uintptr_t)(mh + 48) = 0;   /* msg_flags */
            return total;
        }
    case SYS_SENDMMSG:
        {
            u64 entries = f->rsi;
            u64 vlen = f->rdx;
            u32 flags = (u32)f->r10;
            if (flags & ~(u32)(MSG_DONTWAIT_L | MSG_NOSIGNAL_L)) return -22;
            if (vlen == 0) return 0;
            if (vlen > 1024) return -22;
            if (!user_range_ok(entries, vlen * 64)) return -14;
            u64 sent = 0;
            i64 last_err = 0;
            for (u64 i = 0; i < vlen; i++) {
                u64 mh = entries + i * 64;
                u64 name = *(u64 *)(uintptr_t)mh;
                u32 namelen = *(u32 *)(uintptr_t)(mh + 8);
                u64 iov_addr = *(u64 *)(uintptr_t)(mh + 16);
                u64 iovlen = *(u64 *)(uintptr_t)(mh + 24);
                if (iovlen == 0 || iovlen > 32 ||
                    !user_range_ok(iov_addr, iovlen * 16)) {
                    last_err = -22;
                    break;
                }
                if (name && !user_range_ok(name, 8)) {
                    last_err = -14;
                    break;
                }
                i64 n = 0;
                for (u64 j = 0; j < iovlen; j++) {
                    u64 base = *(u64 *)(uintptr_t)(iov_addr + j * 16);
                    u64 len = *(u64 *)(uintptr_t)(iov_addr + j * 16 + 8);
                    if (!len) continue;
                    i64 k = sys_sendto(f->rdi, base, len, flags,
                                       name, namelen);
                    if (k < 0) { last_err = k; break; }
                    n += k;
                    if ((u64)k != len) break;
                }
                if (n <= 0) break;
                *(u32 *)(uintptr_t)(mh + 56) = (u32)n;
                sent++;
            }
            if (!sent && last_err) return last_err;
            return (i64)sent;
        }
    case SYS_RECVFROM:
        return sys_recvfrom(f->rdi, f->rsi, f->rdx, f->r10, f->r8, f->r9);
    case 144: /* compatibility alias for legacy baked C ELF */
        return sys_recvfrom(f->rdi, f->rsi, f->rdx, f->r10, f->r8, f->r9);
    case SYS_SHUTDOWN:
        return sys_shutdown(f->rdi, f->rsi);
    case SYS_GETSOCKNAME:
        return sys_sockname(f->rdi, f->rsi, f->rdx, 0);
    case SYS_GETPEERNAME:
        return sys_sockname(f->rdi, f->rsi, f->rdx, 1);
    case SYS_READ:
        return sys_read(f->rdi, f->rsi, f->rdx);
    case SYS_WRITE:
        return sys_write(f->rdi, f->rsi, f->rdx);
    case SYS_OPEN:
        return sys_open(f->rdi, f->rsi);
    case SYS_CLOSE:
        return sys_close(f->rdi);
    case SYS_STAT:
        return sys_stat(f->rdi, f->rsi);
    case SYS_FSTAT:
        return sys_fstat(f->rdi, f->rsi);
    case SYS_LSEEK:
        return sys_lseek(f->rdi, (i64)f->rsi, f->rdx);
    case SYS_BRK:
        return sys_brk(f->rdi);
    case SYS_IOCTL:
        return sys_ioctl(f->rdi, f->rsi, f->rdx);
    case SYS_ACCESS:
        return sys_access(f->rdi);
    case SYS_MMAP:
        return sys_mmap(f->rdi, f->rsi, f->rdx, f->r10,
                        (i64)f->r8, f->r9);
    case SYS_MUNMAP:
        return sys_munmap(f->rdi, f->rsi);
    case SYS_MPROTECT:
        return sys_mprotect(f->rdi, f->rsi, f->rdx);
    case SYS_POLL:
        return sys_poll(f->rdi, f->rsi, (i64)f->rdx);
    case SYS_SELECT:
        return sys_select(f->rdi, f->rsi, f->rdx, f->r10, f->r8);
    case SYS_DUP:
        return sys_dup(f->rdi);
    case SYS_DUP2:
        return sys_dup2(f->rdi, f->rsi);
    case SYS_PIPE:
        return sys_pipe(f->rdi);
    case SYS_PIPE2:
        return sys_pipe2(f->rdi, f->rsi);
    case SYS_READV:
        return sys_readv(f->rdi, f->rsi, f->rdx);
    case SYS_WRITEV:
        return sys_writev(f->rdi, f->rsi, f->rdx);
    case SYS_PREAD64:
        return sys_pread64(f->rdi, f->rsi, f->rdx, (i64)f->r10);
    case SYS_PWRITE64:
        return sys_pwrite64(f->rdi, f->rsi, f->rdx, (i64)f->r10);
    case SYS_FCNTL:
        return sys_fcntl(f->rdi, f->rsi, f->rdx);
    case SYS_FORK:
        return sys_fork();
    case SYS_EXECVE:
        return sys_execve(f->rdi);
    case SYS_WAIT4:
        return sys_wait4((i64)f->rdi, f->rsi, f->rdx);
    case SYS_GETUID:
    case SYS_GETEUID:
    case SYS_GETGID:
    case SYS_GETEGID:
        return 0;
    case SYS_GETPPID:
        return g_current ? g_current->ppid : 0;
    case SYS_GETTID:
        return g_current ? g_current->pid : 1;
    case SYS_ARCH_PRCTL:
        return sys_arch_prctl(f->rdi, f->rsi);
    case SYS_SET_TID_ADDRESS:
        return sys_set_tid_address(f->rdi);
    case SYS_SET_ROBUST_LIST:
        return sys_set_robust_list(f->rdi, f->rsi);
    case SYS_RSEQ:
        if (f->rsi && !user_range_ok(f->rdi, f->rsi)) return -14;
        return 0;
    case SYS_NANOSLEEP: {
        if (!user_range_ok(f->rdi, sizeof(user_timespec_t))) return -14;
        const user_timespec_t *req = (const user_timespec_t *)(uintptr_t)f->rdi;
        u64 ms = (u64)req->tv_sec * 1000u + (u64)req->tv_nsec / 1000000u;
        if (ms > 60000u) ms = 60000u;
        pit_sleep_ms((u32)ms);
        return 0;
    }
    case SYS_GETPID:
        return g_current ? g_current->pid : 1;
    case SYS_GETCWD:
        return sys_getcwd(f->rdi, f->rsi);
    case SYS_CHDIR:
        return sys_chdir(f->rdi);
    case SYS_MKDIR:
        return sys_mkdir(f->rdi);
    case SYS_RMDIR:
        return sys_rmdir(f->rdi);
    case SYS_UNLINK:
        return sys_unlink(f->rdi);
    case SYS_RENAME:
        return sys_rename(f->rdi, f->rsi);
    case SYS_GETDENTS64:
        return sys_getdents64(f->rdi, f->rsi, f->rdx);

    case SYS_FSYNC:
        return userfs_autosave() == 0 ? 0 : -5; /* -EIO */

    case SYS_GETRANDOM:
        return sys_getrandom(f->rdi, f->rsi, f->rdx);

    case SYS_GETTIMEOFDAY: {
        if (f->rdi == 0) {
            return 0;
        }
        if (!user_range_ok(f->rdi, sizeof(user_timeval_t))) {
            return -14;                 /* -EFAULT */
        }
        user_timespec_t ts;
        int rc = kernel_timespec(CLOCK_REALTIME, &ts);
        if (rc != 0) {
            return rc;
        }
        user_timeval_t tv = { ts.tv_sec, ts.tv_nsec / 1000 };
        memcpy((void *)(uintptr_t)f->rdi, &tv, sizeof(tv));
        return 0;
    }

    case SYS_UNAME:
        return sys_uname(f->rdi);

    case SYS_CLOCK_GETTIME: {
        if (!user_range_ok(f->rsi, sizeof(user_timespec_t))) {
            return -14;                 /* -EFAULT */
        }
        return kernel_timespec((int)f->rdi,
                               (user_timespec_t *)(uintptr_t)f->rsi);
    }

    case SYS_EXIT:
        proc_exit((int)f->rdi);
        return 0;                       /* not reached */

    case SYS_EXIT_GROUP:
        proc_exit((int)f->rdi);
        return 0;                       /* not reached */

    case SYS_SIGALTSTACK:
        return 0;

    case SYS_RT_SIGACTION:
        return sys_rt_sigaction((i64)f->rdi, f->rsi, f->rdx, f->r10);
    case SYS_RT_SIGPROCMASK:
        return sys_rt_sigprocmask((i64)f->rdi, f->rsi, f->rdx, f->r10);
    case SYS_RT_SIGRETURN:
        return sys_rt_sigreturn(f, f->rdi);
    case SYS_KILL:
        return sys_kill((i64)f->rdi, (i64)f->rsi);
    case SYS_TGKILL:
        return sys_kill((i64)f->rsi, (i64)f->rdx);
    case SYS_PXAL_VFS:
        return sys_pxal_vfs((i64)f->rdi, f->rsi, f->rdx, f->r10);

    default:
        return -38;                     /* -ENOSYS */
    }
}

/* Signal delivery wraps every syscall: a signal that woke a blocked
 * syscall aborts it with -EINTR before it re-runs, and any signal left
 * pending by the completed syscall is handled before returning to
 * ring 3. Blocking syscalls never return through here (they restart
 * the SYSCALL instruction when resumed), so the entry check above is
 * the only place that hooks a wakeup. */
i64 syscall_dispatch(syscall_frame_t *f)
{
    g_active_frame = f;
    user_proc_t *p = g_current;

    if (p && (i64)f->rax != SYS_RT_SIGRETURN && p->sig_restart_blocked) {
        p->sig_restart_blocked = 0;
        if (sig_boundary(f, -4)) return 0;    /* handler entered */
    }

    i64 r = syscall_dispatch_inner(f);

    if (p && g_current == p) {
        sig_boundary(f, r);                   /* may enter a handler */
    }
    return r;
}

/* Copy PT_LOAD segments into the reserved user window. */
static int load_elf(const u8 *elf, size_t size, u64 *entry_out)
{
    if (size < sizeof(elf64_ehdr_t)) {
        kputs("userland: ELF header is truncated\n");
        return -1;
    }

    const elf64_ehdr_t *h = (const elf64_ehdr_t *)elf;
    if (h->ident[0] != 0x7F || h->ident[1] != 'E' ||
        h->ident[2] != 'L' || h->ident[3] != 'F' ||
        h->ident[4] != 2 || h->ident[5] != 1 || h->ident[6] != 1) {
        kputs("userland: not a little-endian ELF64 image\n");
        return -1;
    }
    if (h->type != ET_EXEC || h->machine != EM_X86_64 ||
        h->phentsize != sizeof(elf64_phdr_t) || h->phnum == 0) {
        kputs("userland: unsupported ELF header\n");
        return -1;
    }
    if (h->phoff > size ||
        (u64)h->phnum * h->phentsize > (u64)size - h->phoff) {
        kputs("userland: program header table is out of bounds\n");
        return -1;
    }

    int loaded = 0;
    for (u16 i = 0; i < h->phnum; i++) {
        const elf64_phdr_t *p = (const elf64_phdr_t *)
            (elf + h->phoff + (u64)i * h->phentsize);

        if (p->type != PT_LOAD) {
            continue;
        }
        if (p->filesz > p->memsz || p->offset > size ||
            p->filesz > (u64)size - p->offset) {
            kputs("userland: bad PT_LOAD file range\n");
            return -1;
        }
        if (p->vaddr < USER_LOAD_BASE || p->vaddr >= USER_LOAD_END ||
            p->memsz > USER_LOAD_END - p->vaddr) {
            kputs("userland: PT_LOAD is outside the user window\n");
            return -1;
        }

        memset((void *)(uintptr_t)p->vaddr, 0, (size_t)p->memsz);
        memcpy((void *)(uintptr_t)p->vaddr, elf + p->offset,
               (size_t)p->filesz);
        loaded++;
    }

    if (loaded == 0 || h->entry < USER_LOAD_BASE || h->entry >= USER_LOAD_END) {
        kputs("userland: ELF has no loadable entry point\n");
        return -1;
    }

    *entry_out = h->entry;
    return loaded;
}

/* Four contiguous table pages: pml4, pdpt, pd, pt. The user window is
 * mapped through the pt page (512 x 4 KiB entries) so fork can share it
 * copy-on-write; the PDE itself stays present|rw|user and the PTEs carry
 * the per-page read-only state. */
static u64 user_cr3_tables(u64 *pt_out)
{
    u64 phys = pmm_alloc_pages(4);
    if (!phys) {
        kputs("userland: cannot allocate user page tables\n");
        return 0;
    }

    u64 *pml4 = (u64 *)(uintptr_t)phys;
    u64 *pdpt = (u64 *)(uintptr_t)(phys + 4096);
    u64 *pd   = (u64 *)(uintptr_t)(phys + 8192);

    memcpy(pml4, (const void *)(uintptr_t)BASE_PML4, 4096);
    memcpy(pdpt, (const void *)(uintptr_t)BASE_PDPT, 4096);
    memcpy(pd,   (const void *)(uintptr_t)BASE_PD,   4096);

    pml4[0] = (phys + 4096) | 0x07;
    pdpt[0] = (phys + 8192) | 0x07;
    pd[USER_LOAD_BASE >> 21] = (phys + 12288) | 0x07;

    *pt_out = phys + 12288;
    return phys;
}

static u64 setup_user_cr3(u64 window_phys, u64 *pt_out)
{
    u64 phys = user_cr3_tables(pt_out);
    if (!phys) return 0;
    u64 *pt = (u64 *)(uintptr_t)(*pt_out);
    for (u64 j = 0; j < USER_WINDOW_PAGES; j++) {
        pt[j] = (window_phys + j * 4096u) | 0x07;   /* present|rw|user */
    }
    return phys;
}

/* Child tables share the parent's window frames, read-only on both
 * sides; the write-fault path (poternx_user_fault) copies a page the
 * first time either process writes to it. */
static u64 setup_user_cr3_cow(user_proc_t *parent, u64 *pt_out)
{
    u64 phys = user_cr3_tables(pt_out);
    if (!phys) return 0;
    u64 *ppt = (u64 *)(uintptr_t)parent->pt_phys;
    u64 *pt = (u64 *)(uintptr_t)(*pt_out);
    for (u64 j = 0; j < USER_WINDOW_PAGES; j++) {
        pt[j] = ppt[j] & ~2ULL;
        ppt[j] &= ~2ULL;
    }
    /* flush the parent's TLB so its stale writable entries are gone */
    __asm__ volatile("mov %0, %%cr3" ::"r"(parent->cr3) : "memory");
    return phys;
}

/* Page-fault hook for copy-on-write (and ring-3 SIGSEGV). Called from
 * the #PF path with the faulting CR3 active; g_current is the faulting
 * process. Returns 1 when the faulting instruction may retry. A
 * write to a shared read-only page copies it first; CR0.WP makes the
 * same path cover kernel copy_to_user writes into shared pages.
 * Unresolvable ring-3 faults kill the process with SIGSEGV. */
int poternx_user_fault(u64 cr2, u64 error, u64 rip)
{
    user_proc_t *p = g_current;
    int user_mode = (error & 4) != 0;
    if (!p || !p->pt_phys) return 0;

    if (cr2 < USER_LOAD_BASE || cr2 >= USER_LOAD_END) {
        if (user_mode) {
            kprintf("userland: SIGSEGV at %p (cr2=%p err=%#llx)\n",
                    (void *)(uintptr_t)rip, (void *)(uintptr_t)cr2,
                    (unsigned long long)error);
            proc_die_signal(11);   /* SIGSEGV */
        }
        return 0;
    }

    u64 *pt = (u64 *)(uintptr_t)p->pt_phys;
    u64 idx = (cr2 - USER_LOAD_BASE) >> 12;
    u64 ent = pt[idx];
    if (!(ent & 1ULL)) {                       /* not present */
        if (user_mode) {
            kprintf("userland: SIGSEGV at %p (cr2=%p err=%#llx)\n",
                    (void *)(uintptr_t)rip, (void *)(uintptr_t)cr2,
                    (unsigned long long)error);
            proc_die_signal(11);
        }
        return 0;
    }

    if ((error & 2) && !(ent & 2ULL)) {        /* write to read-only page */
        u64 frame = ent & PTE_FRAME_MASK;
        if (!proc_frame_shared(frame, p)) {
            pt[idx] = ent | 2ULL;              /* sole owner: reclaim RW */
        } else {
            u64 nf = pmm_alloc_page();
            if (!nf) {
                if (user_mode) proc_die_signal(11);
                return 0;
            }
            memcpy((void *)(uintptr_t)nf,
                   (const void *)(uintptr_t)frame, 4096);
            pt[idx] = nf | 0x07ULL;
        }
        __asm__ volatile("invlpg (%0)" ::"r"(cr2) : "memory");
        return 1;
    }

    if (user_mode) proc_die_signal(11);
    return 0;
}

static void userland_proc_init(void)
{
    memset(g_procs, 0, sizeof(g_procs));
    memset(g_user_open, 0, sizeof(g_user_open));
    memset(g_user_pipes, 0, sizeof(g_user_pipes));
    g_current = 0;
    g_active_frame = 0;
    g_next_pid = 1;
    g_session_done = 0;
    g_session_status = 0;
}

static int userland_run_args(const u8 *elf, size_t size,
                             int argc, const char *const *argv)
{
    userfs_init();
    userland_proc_init();

    user_proc_t *root = &g_procs[0];
    root->pid = g_next_pid++;
    root->ppid = 0;
    root->window_phys = USER_LOAD_BASE;
    root->cr3 = setup_user_cr3(USER_LOAD_BASE, &root->pt_phys);
    if (!root->cr3) {
        return -1;
    }
    strcpy(root->cwd, g_userfs_cwd_seed);
    root->brk = USER_BRK_BASE;
    root->mmap_floor = USER_BRK_LIMIT;

    root->user_rflags = 0x202;
    root->state = PROC_RUNNING;
    g_current = root;

    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1u);   /* SCE: enable SYSCALL */
    wrmsr(MSR_STAR,
          ((u64)GDT_USER_CODE << 48) | ((u64)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (u64)(uintptr_t)syscall_entry);
    wrmsr(MSR_CSTAR, 0);
    wrmsr(MSR_SFMASK, 0x3000u);   /* clear IOPL; keep IF for PIT polling */

    u64 old_cr3 = read_cr3();
    write_cr3(root->cr3);
    wrmsr(MSR_FS_BASE, 0);

    u64 entry = 0;
    int segments = load_elf(elf, size, &entry);
    if (segments < 0) {
        write_cr3(old_cr3);
        pmm_free_pages(root->cr3, 3);
        g_current = 0;
        return -1;
    }

    kprintf("userland: %d PT_LOAD segment(s), entry %p\n",
            segments, (void *)(uintptr_t)entry);

    root->user_rsp = make_user_stack(argc, argv, entry);
    root->user_rip = entry;
    user_enter(entry, root->user_rsp);

    /* The root process has exited; restore the kernel address space. */
    write_cr3(old_cr3);
    wrmsr(MSR_FS_BASE, 0);

    /* Preserve the session cwd for the next runelf invocation. */
    memcpy(g_userfs_cwd_seed, root->cwd, USERFS_NAME_MAX);

    for (int i = 0; i < PROC_MAX; i++) {
        user_proc_t *p = &g_procs[i];
        if (p->state != 0 || p->cr3 || p->window_phys) {
            proc_release_window(p);
        }
    }
    int status = g_session_status;
    userland_proc_init();

    kputs("userland: process exited\n");
    return status;
}

int userland_run(const u8 *elf, size_t size)
{
    return userland_run_args(elf, size, 0, 0);
}

int userland_fat_run(const char *name)
{
    char path[96];
    if (!name || !*name || strlen(name) > 60) return -1;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || (*p == '.' && p[1] == '.')) return -1;
    }
    strcpy(path, "/apps/bin/");
    strcpy(path + 10, name);
    int size = fatfs_size(path);
    if (size <= 0 || size > 1024 * 1024) return -1;
    u8 *buf = (u8 *)kmalloc((size_t)size);
    if (!buf) return -1;
    int n = fatfs_read(path, (char *)buf, (u32)size);
    if (n != size) {
        kfree(buf);
        return -1;
    }
    int rc = userland_run_args(buf, (size_t)n, 0, 0);
    kfree(buf);
    return rc;
}

int userland_pxal(int argc, const char *const *argv)
{
    return userland_run_args(pxal_elf, PXAL_ELF_SIZE, argc, argv);
}

int userland_demo(void)
{
    return userland_run(hello_elf, HELLO_ELF_SIZE);
}

int userland_info(void)
{
    return userland_run(info_elf, INFO_ELF_SIZE);
}

int userland_heap(void)
{
    return userland_run(uheap_elf, UHEAP_ELF_SIZE);
}

int userland_writefile(void)
{
    return userland_run(writefile_elf, WRITEFILE_ELF_SIZE);
}

int userland_cat(void)
{
    return userland_run(cat_elf, CAT_ELF_SIZE);
}

int userland_ls(void)
{
    return userland_run(ls_elf, LS_ELF_SIZE);
}

int userland_stat(void)
{
    return userland_run(ustat_elf, USTAT_ELF_SIZE);
}

int userland_rm(void)
{
    return userland_run(urm_elf, URM_ELF_SIZE);
}

int userland_dir(void)
{
    return userland_run(udir_elf, UDIR_ELF_SIZE);
}

int userland_dns(void)
{
    return userland_run(udns_elf, UDNS_ELF_SIZE);
}

int userland_http(void)
{
    return userland_run(uhttp_elf, UHTTP_ELF_SIZE);
}

int userland_abi(void)
{
    return userland_run(abi_elf, ABI_ELF_SIZE);
}

int userland_proc(void)
{
    return userland_run(proc_elf, PROC_ELF_SIZE);
}
