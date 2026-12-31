#pragma once

#include "types.h"

/* Fixed user window in a reserved 2 MiB area outside the kernel image,
 * BSS, framebuffer, and kernel heap. */
#define USER_LOAD_BASE 0x2000000ULL
#define USER_LOAD_END  0x2200000ULL
#define USER_STACK_TOP 0x21F0000ULL
#define USER_BRK_BASE  0x2090000ULL
#define USER_BRK_LIMIT 0x21E0000ULL

/* Persistent userfs snapshot v3: LBA 4096 (2 MiB), 288 sectors (144 KiB)
 * per slot; slots at 4096/4384, commit header at 4672. The v2 layout
 * (128-sector slots at 4096/4224, header at 4352, 1 KiB files) is still
 * read and migrated on load. */
#define USERFS_DISK_LBA            4096u
#define USERFS_DISK_SLOT_SECTORS   288u
#define USERFS_DISK_SLOTS          2u
#define USERFS_DISK_HEADER_LBA     (USERFS_DISK_LBA + USERFS_DISK_SLOT_SECTORS * USERFS_DISK_SLOTS)
#define USERFS_DISK_SECTORS        (USERFS_DISK_SLOT_SECTORS * USERFS_DISK_SLOTS)

/* Stack grows down: the first field is the last register pushed. */
typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rbp, rdi, rsi, rdx, rcx, rbx, rax;
} PACKED syscall_frame_t;

/* Minimal writable RAM filesystem exposed through the Linux file ABI. */
typedef struct {
    const char *name;
    const char *data;
    u32 size;
} userfs_entry_t;

typedef struct {
    i64 tv_sec;
    i64 tv_nsec;
} user_timespec_t;

typedef struct {
    i64 tv_sec;
    i64 tv_usec;
} user_timeval_t;

typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
} user_utsname_t;

void syscall_entry(void);
i64  syscall_dispatch(syscall_frame_t *frame);
void user_enter(u64 entry, u64 stack);
void user_resume(syscall_frame_t *frame, u64 rsp, u64 rip, u64 rflags);
void kernel_return(void);

int userland_run(const u8 *elf, size_t size);
int userland_fat_run(const char *name);
int userland_pxal(int argc, const char *const *argv);
int userland_demo(void);
int userland_info(void);
int userland_heap(void);
int userland_writefile(void);
int userland_cat(void);
int userland_ls(void);
int userland_stat(void);
int userland_rm(void);
int userland_dir(void);
int userland_dns(void);
int userland_http(void);
int userland_abi(void);
int userland_proc(void);

/* Kernel-facing access to the writable RAM filesystem. */
void userfs_kernel_init(void);
int  userfs_kernel_count(void);
const char *userfs_kernel_name(int index);
u32  userfs_kernel_size(int index);
int  userfs_kernel_read(const char *name, char *buf, u32 cap);
int  userfs_kernel_write(const char *name, const char *data, u32 len);
int  userfs_kernel_unlink(const char *name);
int  userfs_kernel_rename(const char *old_name, const char *new_name);
int  userfs_kernel_stat(const char *name, u32 *size_out, u32 *mode_out);
int  userfs_kernel_mkdir(const char *name);
int  userfs_kernel_chdir(const char *path);
const char *userfs_kernel_cwd(void);
int  userfs_kernel_isdir(int index);

/* Snapshot the RAM fs into the disk image, or restore it from disk.
 * userfs_save(): 0 ok, -1 disk error.
 * userfs_load(): 0 restored, 1 no valid snapshot, -1 disk error. */
int  userfs_save(void);
int  userfs_load(void);
int  userfs_load_previous(void);   /* undo: restore the other slot */

/* Raw snapshot-disk sector access (priority dispatch) for other
 * kernel consumers such as the FAT driver. */
int  userfs_disk_read(u32 lba, u16 count, void *buf);
int  userfs_disk_write(u32 lba, u16 count, const void *buf);

/* Any mutation marks the fs dirty; the shell flushes it after each command. */
void userfs_mark_dirty(void);
int  userfs_autosave(void);
