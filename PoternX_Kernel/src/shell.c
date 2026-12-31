#include "shell.h"
#include "ac97.h"
#include "usb.h"
#include "console.h"
#include "keyboard.h"
#include "serial.h"
#include "vga.h"
#include "string.h"
#include "pit.h"
#include "pmm.h"
#include "heap.h"
#include "cpu.h"
#include "smp.h"
#include "rtc.h"
#include "panic.h"
#include "selftest.h"
#include "io.h"
#include "bootinfo.h"
#include "userland.h"
#include "virtio_net.h"
#include "net_icmp.h"
#include "net_dns.h"
#include "net_tcp.h"
#include "net_config.h"
#include "net_dhcp.h"
#include "fatfs.h"
#include "ext2fs.h"
#include "ehci.h"
#include "xhci.h"
#include "version.h"

#define LINE_MAX 128

static void speaker_on(u32 hz)
{
    if (hz < 20) {
        hz = 20;
    }
    u32 divisor = 1193182u / hz;
    outb(0x43, 0xB6);
    outb(0x42, (u8)(divisor & 0xFF));
    outb(0x42, (u8)((divisor >> 8) & 0xFF));
    u8 tmp = inb(0x61);
    if ((tmp & 3) != 3) {
        outb(0x61, (u8)(tmp | 3));
    }
}

static void speaker_off(void)
{
    outb(0x61, (u8)(inb(0x61) & 0xFC));
}

static void cmd_help(void)
{
    kprintf_colored(VGA_LIGHT_CYAN, "PoternX shell commands\n");
    kputs("  help              this list\n");
    kputs("  about / version   kernel and bootloader information\n");
    kputs("  sysinfo           about + memory + cpu + time\n");
    kputs("  mem               physical memory and heap statistics\n");
    kputs("  heap              heap block dump\n");
    kputs("  cpu               CPUID vendor/brand/features\n");
    kputs("  smp               online CPUs (MADT/LAPIC) + IPI probe\n");
    kputs("  video             VGA text console details\n");
    kputs("  net [arp|dhcp]    adapter status / ARP test / DHCP lease\n");
    kputs("  ping [host]       ICMP echo test via virtio-net\n");
    kputs("  dns [name]        UDP DNS lookup (default localhost)\n");
    kputs("  http [host] [path] minimal TCP/HTTP GET\n");
    kputs("  time              CMOS real-time clock\n");
    kputs("  uptime / ticks    time since boot\n");
    kputs("  echo <text>       print text\n");
    kputs("  clear             clear the screen\n");
    kputs("  ls / cat <f>      list/read RAM userfs\n");
    kputs("  write <f> <text>  create/overwrite file in RAM userfs\n");
    kputs("  touch <f> / mkdir create file/dir\n");
    kputs("  rm <f> / rmdir    remove file/empty dir\n");
    kputs("  mv a b / cp a b   rename/copy file\n");
    kputs("  stat f / cat f    stat/read file\n");
    kputs("  cd / pwd          change/show cwd\n");
    kputs("  savefs / loadfs   commit / undo userfs snapshot\n");
    kputs("  color <0-15>      change the text colour\n");
    kputs("  tty               open COM1 serial TTY (Ctrl+] to return)\n");
    kputs("  beep [hz] [ms]    tone (AC97 if present, else PC speaker)\n");
    kputs("  sound [hz] [ms]   AC97 status / play tone\n");
    kputs("  usb               USB UHCI / mass-storage status\n");
    kputs("  fat [path]        list the FAT volume / a directory\n");
    kputs("  fatcat <path>     print a FAT file\n");
    kputs("  fatwrite <p> <t>  write text to a FAT file\n");
    kputs("  fatrm <path>      delete a FAT file\n");
    kputs("  ext2 [path]       list the ext2 volume / a directory (RO)\n");
    kputs("  ext2cat <path>    print an ext2 file (RO)\n");
    kputs("  logo / snow       show a little art\n");
    kputs("  runelf [image]    hello info heap writefile cat ls stat rm dir dns http abi proc\n");
    kputs("  pxal <cmd> ...    PoternX App Installer (install/remove/info/verify/--version)\n");
    kputs("  test              run allocator self-tests\n");
    kputs("  panic             deliberately panic the kernel\n");
    kputs("  crash             deliberately page-fault\n");
    kputs("  reboot            reboot the machine\n");
    kputs("  halt              halt the CPU\n");
    kputs("  poweroff / quit   ACPI S5 poweroff\n");
}

static void cmd_about(void)
{
    kprintf_colored(VGA_LIGHT_CYAN, "PoternX Kernel v%s \"%s\"\n",
                    POTERNX_VERSION, POTERNX_CODENAME);
    kprintf("  bootloader : PotLoader v%s\n", POTLOADER_VERSION);
    kprintf("  architecture: x86-64 (64-bit long mode)\n");
    kprintf("  built      : %s %s\n", __DATE__, __TIME__);
    if (g_bootinfo) {
        kprintf("  kernel     : %p .. %p (%llu KiB)\n",
                (void *)(uintptr_t)g_bootinfo->kernel_phys,
                (void *)(uintptr_t)(g_bootinfo->kernel_phys + g_bootinfo->kernel_size),
                g_bootinfo->kernel_size / 1024);
        kprintf("  boot drive : 0x%x, E820 entries: %u\n",
                g_bootinfo->boot_drive, g_bootinfo->memmap_count);
    }
}

static void cmd_mem(void)
{
    u64 total = pmm_total_bytes();
    u64 used  = pmm_used_bytes();
    u64 freeb = total - used;

    kprintf("physical : %llu MiB total, %llu MiB used, %llu MiB free\n",
            total / (1024 * 1024), used / (1024 * 1024), freeb / (1024 * 1024));
    kprintf("pages    : %llu total, %llu used, %llu free (%llu bytes/page)\n",
            pmm_total_pages(), pmm_used_pages(), pmm_free_pages_count(),
            (u64)PAGE_SIZE);
    kprintf("heap     : %p, %llu KiB total, %llu KiB used, %llu KiB free\n",
            (void *)(uintptr_t)heap_start(), heap_total_bytes() / 1024,
            heap_used_bytes() / 1024, heap_free_bytes() / 1024);
    if (g_bootinfo) {
        kprintf("kernel   : %p .. %p\n",
                (void *)(uintptr_t)g_bootinfo->kernel_phys,
                (void *)(uintptr_t)(g_bootinfo->kernel_phys + g_bootinfo->kernel_size));
    }
}

static void cmd_logo(void)
{
    kprintf_colored(VGA_LIGHT_CYAN,
        "   ____        _              _  __\n"
        "  |  _ \\ ___  | |_ ___ _ __ _| | \\ \\/ /\n"
        "  | |_) / _ \\ | __/ _ \\ '__| | |  \\  /\n"
        "  |  __/ (_) || ||  __/ |  | |_|  /  \\\n"
        "  |_|   \\___/  \\__\\___|_|   \\___| /_/\\_\\\n");
    kprintf_colored(VGA_LIGHT_CYAN, "        PoternX Kernel v%s\n", POTERNX_VERSION);
}

static void cmd_snow(void)
{
    kprintf_colored(VGA_LIGHT_CYAN,
        "        *        .         *        .\n"
        "   .          *        .        *\n"
        "        .         POTERNX         .\n"
        "   *          .      SNOW      *\n"
        "        .         *        .\n"
        "   .        *         .         *\n");
    kputs("        the snow falls on long mode\n");
}

static void cmd_video(char **argv, int argc)
{
    (void)argv;
    if (argc > 1) {
        kputs("video   : mode switching is not available (VGA text 80x25 only)\n");
        return;
    }
    kprintf("video   : VGA text %ux%u at 0x00000000000b8000\n",
            g_bootinfo ? g_bootinfo->vga_width : 80,
            g_bootinfo ? g_bootinfo->vga_height : 25);
    kputs("console : 16 colours, output mirrored to COM1 (serial)\n");
}

static void net_put16(u8 *p, u16 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static void fmt_ipv4(char *out, const u8 ip[4])
{
    char *p = out;
    for (int i = 0; i < 4; i++) {
        u32 v = ip[i];
        char tmp[4];
        int n = 0;
        if (!v) tmp[n++] = '0';
        while (v) {
            tmp[n++] = (char)('0' + v % 10u);
            v /= 10u;
        }
        while (n) *p++ = tmp[--n];
        if (i < 3) *p++ = '.';
    }
    *p = 0;
}

static void cmd_net_arp(void)
{
    const u8 *mac = vnet_mac();
    u8 frame[60];
    u8 buf[512];
    int i, len;

    if (!vnet_active()) {
        kputs("net arp: no virtio-net device\n");
        return;
    }
    memset(frame, 0, sizeof(frame));
    for (i = 0; i < 6; i++) {
        frame[i] = 0xFF;
        frame[6 + i] = mac[i];
        frame[22 + i] = mac[i];
    }
    net_put16(frame + 12, 0x0806);       /* Ethernet: ARP */
    net_put16(frame + 14, 0x0001);       /* hardware: Ethernet */
    net_put16(frame + 16, 0x0800);       /* protocol: IPv4 */
    frame[18] = 6;
    frame[19] = 4;
    net_put16(frame + 20, 0x0001);       /* request */
    memcpy(frame + 28, net_config_ip(), 4);
    memcpy(frame + 38, net_config_gw(), 4);

    if (vnet_send(frame, sizeof(frame)) < 0) {
        kputs("net arp: transmit failed\n");
        return;
    }
    {
        const u8 *gw = net_config_gw();
        kprintf("net arp: request sent to %u.%u.%u.%u\n",
                (unsigned)gw[0], (unsigned)gw[1],
                (unsigned)gw[2], (unsigned)gw[3]);
    }

    for (i = 0; i < 200; i++) {
        vnet_poll();
        while ((len = vnet_recv(buf, sizeof(buf))) >= 0) {
            if (len >= 42 && buf[12] == 0x08 && buf[13] == 0x06 &&
                buf[20] == 0x00 && buf[21] == 0x02 &&
                memcmp(buf + 38, net_config_ip(), 4) == 0) {
                const u8 *gw = net_config_gw();
                kprintf("net arp: reply from %u.%u.%u.%u (%02x:%02x:%02x:%02x:%02x:%02x)\n",
                        (unsigned)gw[0], (unsigned)gw[1],
                        (unsigned)gw[2], (unsigned)gw[3],
                        (unsigned)buf[22], (unsigned)buf[23], (unsigned)buf[24],
                        (unsigned)buf[25], (unsigned)buf[26], (unsigned)buf[27]);
                return;
            }
        }
        pit_sleep_ms(10);
    }
    kputs("net arp: no reply\n");
}

static void cmd_net(char **argv, int argc)
{
    const u8 *mac;
    u64 f;

    if (argc > 1 && !strcmp(argv[1], "arp")) {
        cmd_net_arp();
        return;
    }
    if (argc > 1 && !strcmp(argv[1], "ping")) {
        net_ping(argc > 2 ? argv[2] : 0);
        return;
    }
    if (argc > 1 && !strcmp(argv[1], "dhcp")) {
        net_dhcp_lease();
        return;
    }
    if (!vnet_active()) {
        kputs("net     : no virtio-net device\n");
        return;
    }
    mac = vnet_mac();
    f = vnet_host_features();
    kprintf("net     : PCI %s, queue %u, features %#x/%#x\n",
            vnet_pci_id(), vnet_queue_size(), (u32)(f >> 32), (u32)f);
    kprintf("mac     : %02x:%02x:%02x:%02x:%02x:%02x\n",
            (unsigned)mac[0], (unsigned)mac[1], (unsigned)mac[2],
            (unsigned)mac[3], (unsigned)mac[4], (unsigned)mac[5]);
    kprintf("link    : %s, rx %u pkt/%u B, tx %u pkt/%u B\n",
            vnet_link_up() ? "up" : "down",
            (unsigned)vnet_rx_packets(), (unsigned)vnet_rx_bytes(),
            (unsigned)vnet_tx_packets(), (unsigned)vnet_tx_bytes());
    net_config_print("ip      ");
}

static void cmd_uptime(void)
{
    u64 ms = pit_uptime_ms();
    kprintf("uptime: %llu.%03llu s (%llu PIT ticks at %u Hz)\n",
            ms / 1000, ms % 1000, pit_ticks(), (u32)PIT_HZ);
}

static void cmd_beep(char **argv, int argc)
{
    u32 hz = (argc > 1) ? (u32)atoi(argv[1]) : 880;
    u32 ms = (argc > 2) ? (u32)atoi(argv[2]) : 150;
    if (hz == 0) {
        hz = 880;
    }
    if (ms == 0 || ms > 5000) {
        ms = 150;
    }
    kprintf("beep: %u Hz for %u ms\n", hz, ms);
    if (ac97_available() && ac97_play_tone(hz, ms) == 0) {
        kprintf("beep: played via AC97\n");
        return;
    }
    speaker_on(hz);
    pit_sleep_ms(ms);
    speaker_off();
}

static void cmd_sound(char **argv, int argc)
{
    if (argc < 2) {
        ac97_print_status();
        return;
    }
    u32 hz = (u32)atoi(argv[1]);
    u32 ms = (argc > 2) ? (u32)atoi(argv[2]) : 300;
    if (hz == 0) {
        hz = 880;
    }
    int rc = ac97_play_tone(hz, ms);
    if (rc == 0) {
        kprintf("sound: played %u Hz for %u ms via AC97\n", hz, ms);
    } else {
        kprintf("sound: playback failed (%d)\n", rc);
    }
}

static void cmd_color(char **argv, int argc)
{
    int c = (argc > 1) ? atoi(argv[1]) : 7;
    c &= 0x0F;
    console_set_color((u8)c);
    kprintf("colour set to %d\n", c);
    kputs("The quick brown fox jumps over the lazy dog.\n");
}

/* VGA text-mode TTY mirrored to COM1.  Colour state lives in the
 * console stream so temporary kprintf_colored() changes restore the
 * selected colour.  Input comes from COM1 or the local keyboard;
 * Ctrl+] (or ESC on the local keyboard) returns to the plain shell. */
static console_stream_t g_tty_stream;
static int g_tty_active;

static void tty_putc(char c, void *ctx)
{
    (void)ctx;
    vga_putc(c);
    if (c == '\n') {
        serial_putc('\r');
    }
    if (c != '\r') {
        serial_putc(c);
    }
}

static void tty_set_color(u8 color, void *ctx)
{
    u8 fg = color & 0x0F;
    u8 ansi = fg < 8 ? (u8)(30 + fg) : (u8)(90 + fg - 8);
    (void)ctx;
    vga_set_color(color);
    serial_write("\x1b[");
    serial_putc((char)('0' + ansi / 10));
    serial_putc((char)('0' + ansi % 10));
    serial_putc('m');
}

static void tty_clear(void *ctx)
{
    (void)ctx;
    vga_clear();
    serial_write("\x1b[2J\x1b[H");
}

static int tty_local_key(void)
{
    int c = keyboard_poll();
    if (c < 0) {
        return -1;
    }
    if (c == 27) {
        return 0x1D; /* local ESC detaches, matching Ctrl+] */
    }
    if (c == '\n' || c == '\r' || c == '\b' || c == '\t' || c == 3 || c == 0x1D) {
        return c;
    }
    if (c >= 32 && c < 127) {
        return c;
    }
    return -1;
}

static void cmd_tty(void)
{
    char line[LINE_MAX];
    int swallow_lf = 0;
    console_stream_t *prev_stream = console_get_stream();

    if (g_tty_active) {
        kputs("tty: already running\n");
        return;
    }

    console_stream_init(&g_tty_stream, tty_putc, tty_set_color, tty_clear, NULL);
    console_set_stream(&g_tty_stream);
    g_tty_active = 1;
    vga_set_color(VGA_LIGHT_GRAY);
    console_stream_set_color(&g_tty_stream, VGA_LIGHT_GRAY);
    console_stream_clear(&g_tty_stream);
    kputs("PoternX TTY (VGA text mode + COM1, 115200 8N1)\n");
    kputs("Same commands. Input: keyboard/COM1.\n");
    kputs("Ctrl+] or ESC returns to the VGA text console.\n\n");

    for (;;) {
        int len = 0;
        int esc = 0;
        kprintf_colored(VGA_LIGHT_CYAN, "poternx");
        kputs(" (tty)> ");

        for (;;) {
            int c = serial_poll();
            if (c < 0) {
                c = tty_local_key();
            }
            if (c < 0) {
                cpu_relax();
                continue;
            }

            if (swallow_lf) {
                swallow_lf = 0;
                if (c == '\n') {
                    continue;
                }
            }
            if (esc == 1) {
                if (c == '[') {
                    esc = 2;
                    continue;
                }
                esc = 0;
                if (c == 0x1D) {
                    goto tty_done;   /* bare Esc over COM1 also detaches */
                }
                continue;
            }
            if (esc == 2) {
                if (c >= 0x40 && c <= 0x7E) {
                    esc = 0;
                }
                continue;
            }
            if (c == 27) {
                esc = 1;
                continue;
            }
            if (c == 0x1D) { /* Ctrl+] detaches the serial TTY. */
                goto tty_done;
            }
            if (c == 3) { /* Ctrl+C clears the current input line. */
                len = 0;
                line[0] = '\0';
                kputs("^C\n");
                break;
            }
            if (c == '\r' || c == '\n') {
                if (c == '\r') {
                    swallow_lf = 1;
                }
                kputc('\n');
                line[len] = '\0';
                break;
            }
            if (c == '\b' || c == 0x7F) {
                if (len > 0) {
                    line[--len] = '\0';
                    kputs("\b \b");
                }
                continue;
            }
            if (c == '\t') {
                c = ' ';
            }
            if (c >= 32 && c < 127 && len < LINE_MAX - 1) {
                line[len++] = (char)c;
                line[len] = '\0';
                kputc((char)c);
            }
        }

        if (len > 0) {
            shell_execute_line(line);
        }
    }

tty_done:
    console_stream_reset_color(&g_tty_stream);
    console_set_stream(prev_stream ? prev_stream : NULL);
    serial_write("\r\n[tty] disconnected; staying on VGA text console.\r\n\x1b[0m");
    g_tty_active = 0;
    kputs("\n");
}

void shell_execute_line(char *line)
{
    char *argv[8];
    int argc = 0;
    char *p = line;

    while (*p && argc < 8) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
        if (argc == 8) {
            /* Truncate extra arguments instead of overflowing argv. */
            while (*p && *p != '\n' && *p != '\r') p++;
            break;
        }
    }
    if (argc == 0) {
        return;
    }

    const char *cmd = argv[0];

    if (!strcmp(cmd, "help")) {
        cmd_help();
    } else if (!strcmp(cmd, "about") || !strcmp(cmd, "version")) {
        cmd_about();
    } else if (!strcmp(cmd, "sysinfo")) {
        cmd_about();
        kputs("\n");
        cmd_mem();
        kputs("\n");
        cpu_print_info();
        kputs("RTC        : ");
        rtc_print();
    } else if (!strcmp(cmd, "mem")) {
        cmd_mem();
    } else if (!strcmp(cmd, "heap")) {
        heap_dump();
    } else if (!strcmp(cmd, "cpu")) {
        cpu_print_info();
    } else if (!strcmp(cmd, "smp")) {
        smp_print_info();
    } else if (!strcmp(cmd, "video")) {
        cmd_video(argv, argc);
    } else if (!strcmp(cmd, "net")) {
        cmd_net(argv, argc);
    } else if (!strcmp(cmd, "ping")) {
        net_ping(argc > 1 ? argv[1] : 0);
    } else if (!strcmp(cmd, "dns")) {
        const char *name = argc > 1 ? argv[1] : "localhost";
        u8 ip[4];
        if (net_dns_query(name, ip) == 0) {
            kprintf("dns: %s -> %u.%u.%u.%u\n", name,
                    (unsigned)ip[0], (unsigned)ip[1],
                    (unsigned)ip[2], (unsigned)ip[3]);
        } else {
            kprintf("dns: %s: resolve failed\n", name);
        }
    } else if (!strcmp(cmd, "http")) {
        char hostbuf[16];
        const char *host;
        if (argc > 1) {
            host = argv[1];
        } else {
            fmt_ipv4(hostbuf, net_config_gw());
            host = hostbuf;
        }
        const char *path = argc > 2 ? argv[2] : "/";
        char body[1024];
        u32 len = 0;
        if (net_http_get(host, 80, path, body, sizeof(body), &len) == 0) {
            body[len < sizeof(body) ? len : sizeof(body) - 1u] = 0;
            kputs("http: first response line: ");
            for (u32 i = 0; i < len && body[i] && body[i] != '\n'; i++) {
                console_putc(body[i]);
            }
            kputs("\n");
            kprintf("http: received %u bytes from %s\n", (unsigned)len, host);
        } else {
            kputs("http: request failed\n");
        }
    } else if (!strcmp(cmd, "time")) {
        kputs("RTC: ");
        rtc_print();
    } else if (!strcmp(cmd, "uptime")) {
        cmd_uptime();
    } else if (!strcmp(cmd, "ticks")) {
        kprintf("PIT ticks: %llu (%u Hz)\n", pit_ticks(), (u32)PIT_HZ);
    } else if (!strcmp(cmd, "echo")) {
        for (int i = 1; i < argc; i++) {
            kputs(argv[i]);
            if (i + 1 < argc) kputc(' ');
        }
        kputc('\n');
    } else if (!strcmp(cmd, "clear")) {
        console_clear();
    } else if (!strcmp(cmd, "ls")) {
        userfs_kernel_init();
        int longfmt = 0, ok = 1, changed = 0;
        const char *path = NULL;
        char oldcwd[64]; oldcwd[0] = 0;
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "-l")) longfmt = 1;
            else path = argv[i];
        }
        if (path) {
            const char *cwd = userfs_kernel_cwd();
            if (cwd) {
                strncpy(oldcwd, cwd, sizeof(oldcwd) - 1);
                oldcwd[sizeof(oldcwd) - 1] = 0;
            }
            if (userfs_kernel_chdir(path) < 0) {
                kprintf("ls: %s: not found\n", path);
                ok = 0;
            } else changed = 1;
        }
        if (ok) {
            int n = userfs_kernel_count();
            if (n == 0) { kputs("(empty)\n"); }
            for (int i = 0; i < n; i++) {
                const char *name = userfs_kernel_name(i);
                u32 sz = userfs_kernel_size(i);
                int isdir = userfs_kernel_isdir(i);
                if (longfmt) {
                    kprintf("  %c %s %8u  %s\n",
                            isdir ? 'd' : '-',
                            isdir ? "drwxr-xr-x" : "-rw-r--r--",
                            (unsigned)sz, name ? name : "?");
                } else {
                    kprintf("  %c %-24s %u\n",
                            isdir ? 'd' : '-', name ? name : "?", (unsigned)sz);
                }
            }
        }
        if (changed) userfs_kernel_chdir(oldcwd);
    } else if (!strcmp(cmd, "cat")) {
        if (argc < 2) { kputs("cat: usage: cat <file>\n"); }
        else {
            u32 sz=0, mode=0;
            if (userfs_kernel_stat(argv[1], &sz, &mode)==0 && (mode & 0170000)==0040000) { kprintf("cat: %s: Is a directory\n", argv[1]); }
            else {
                char buf[1024];
                int n = userfs_kernel_read(argv[1], buf, sizeof(buf) - 1);
                if (n < 0) kprintf("cat: %s: not found\n", argv[1]);
                else {
                    buf[n] = 0;
                    kputs(buf);
                    if (n == 0 || buf[n - 1] != '\n') kputc('\n');
                }
            }
        }
    } else if (!strcmp(cmd, "write")) {
        if (argc < 3) { kputs("write: usage: write <file> <text...>\n"); }
        else {
            char text[512];
            int pos = 0;
            for (int i = 2; i < argc && pos < (int)sizeof(text) - 1; i++) {
                if (i > 2 && pos < (int)sizeof(text) - 1) text[pos++] = ' ';
                for (const char *q = argv[i]; *q && pos < (int)sizeof(text) - 1; q++)
                    text[pos++] = *q;
            }
            text[pos] = 0;
            int n = userfs_kernel_write(argv[1], text, (u32)pos);
            if (n < 0) kprintf("write: %s: failed\n", argv[1]);
            else kprintf("wrote %d bytes to %s\n", n, argv[1]);
        }
    } else if (!strcmp(cmd, "rm")) {
        if (argc < 2) { kputs("rm: usage: rm <file>\n"); }
        else {
            u32 sz=0, mode=0;
            if (userfs_kernel_stat(argv[1], &sz, &mode)==0 && (mode & 0170000)==0040000) kprintf("rm: %s: is a directory\n", argv[1]);
            else if (userfs_kernel_unlink(argv[1]) < 0) kprintf("rm: %s: not found\n", argv[1]);
            else kprintf("removed %s\n", argv[1]);
        }
    } else if (!strcmp(cmd, "mv")) {
        if (argc < 3) { kputs("mv: usage: mv <old> <new>\n"); }
        else if (userfs_kernel_rename(argv[1], argv[2]) < 0) kprintf("mv: failed\n");
        else kprintf("renamed %s -> %s\n", argv[1], argv[2]);
    } else if (!strcmp(cmd, "cp")) {
        if (argc < 3) { kputs("cp: usage: cp <src> <dst>\n"); }
        else {
            u32 sz=0, mode=0;
            if (userfs_kernel_stat(argv[1], &sz, &mode)==0 && (mode & 0170000)==0040000) { kprintf("cp: %s: Is a directory\n", argv[1]); }
            else {
                char buf[1024]; int n = userfs_kernel_read(argv[1], buf, sizeof(buf) - 1);
                if (n < 0) kprintf("cp: %s: not found\n", argv[1]);
                else if (userfs_kernel_write(argv[2], buf, (u32)n) < 0) kprintf("cp: %s: failed\n", argv[2]);
                else kprintf("copied %s -> %s\n", argv[1], argv[2]);
            }
        }
    } else if (!strcmp(cmd, "touch")) {
        if (argc < 2) { kputs("touch: usage: touch <file>\n"); }
        else if (userfs_kernel_write(argv[1], "", 0) < 0) kprintf("touch: failed\n");
        else kprintf("touched %s\n", argv[1]);
    } else if (!strcmp(cmd, "mkdir")) {
        if (argc < 2) { kputs("mkdir: usage: mkdir <dir>\n"); }
        else if (userfs_kernel_mkdir(argv[1]) < 0) kprintf("mkdir: failed\n");
        else kprintf("created %s\n", argv[1]);
    } else if (!strcmp(cmd, "rmdir")) {
        if (argc < 2) { kputs("rmdir: usage: rmdir <dir>\n"); }
        else if (userfs_kernel_unlink(argv[1]) < 0) kprintf("rmdir: failed\n");
        else kprintf("removed %s\n", argv[1]);
    } else if (!strcmp(cmd, "cd")) {
        const char *path = argc < 2 ? "/" : argv[1];
        if (userfs_kernel_chdir(path) < 0) kprintf("cd: %s: no such dir\n", path);
    } else if (!strcmp(cmd, "pwd")) {
        kputs(userfs_kernel_cwd()); kputs("\n");
    } else if (!strcmp(cmd, "savefs")) {
        if (userfs_save() == 0) kputs("userfs saved to disk\n");
        else kputs("savefs: disk write failed\n");
    } else if (!strcmp(cmd, "loadfs")) {
        int rc = userfs_load_previous();
        if (rc == 0) kputs("userfs restored from previous snapshot\n");
        else if (rc == 1) kputs("loadfs: no saved filesystem\n");
        else kputs("loadfs: disk read failed\n");
    } else if (!strcmp(cmd, "stat")) {
        if (argc < 2) { kputs("stat: usage: stat <file>\n"); }
        else {
            u32 sz = 0, mode = 0;
            if (userfs_kernel_stat(argv[1], &sz, &mode) < 0) kprintf("stat: %s: not found\n", argv[1]);
            else kprintf("  file: %s\n  size: %u\n  mode: %o\n", argv[1], (unsigned)sz, (unsigned)mode);
        }
    } else if (!strcmp(cmd, "color")) {
        cmd_color(argv, argc);
    } else if (!strcmp(cmd, "tty")) {
        cmd_tty();
    } else if (!strcmp(cmd, "beep")) {
        cmd_beep(argv, argc);
    } else if (!strcmp(cmd, "sound")) {
        cmd_sound(argv, argc);
    } else if (!strcmp(cmd, "usb")) {
        usb_print_status();
        ehci_print_status();
        xhci_print_status();
    } else if (!strcmp(cmd, "fat")) {
        fatfs_list(argc > 1 ? argv[1] : 0);
    } else if (!strcmp(cmd, "fatcat")) {
        if (argc > 1) fatfs_cat(argv[1]);
        else kputs("fatcat: usage: fatcat <path>\n");
    } else if (!strcmp(cmd, "fatwrite")) {
        static char text[512];
        int pos = 0;
        if (argc < 3) {
            kputs("fatwrite: usage: fatwrite <path> <text...>\n");
        } else {
            for (int i = 2; i < argc; i++) {
                const char *w = argv[i];
                if (i > 2 && pos < (int)sizeof(text) - 1) text[pos++] = ' ';
                while (*w && pos < (int)sizeof(text) - 1) text[pos++] = *w++;
            }
            text[pos] = 0;
            if (fatfs_write(argv[1], text, (u32)pos) == 0)
                kprintf("fatwrite: wrote %u bytes to %s\n",
                        (unsigned)pos, argv[1]);
        }
    } else if (!strcmp(cmd, "fatrm")) {
        if (argc > 1) {
            if (fatfs_remove(argv[1]) == 0)
                kprintf("fatrm: removed %s\n", argv[1]);
        } else kputs("fatrm: usage: fatrm <path>\n");
    } else if (!strcmp(cmd, "ext2")) {
        ext2_list(argc > 1 ? argv[1] : 0);
    } else if (!strcmp(cmd, "ext2cat")) {
        if (argc > 1) ext2_cat(argv[1]);
        else kputs("ext2cat: usage: ext2cat <path>\n");
    } else if (!strcmp(cmd, "logo")) {
        cmd_logo();
    } else if (!strcmp(cmd, "snow")) {
        cmd_snow();
    } else if (!strcmp(cmd, "runelf")) {
        const char *image = argc > 1 ? argv[1] : "hello";
        int rc;
        if (!strcmp(image, "hello")) {
            rc = userland_demo();
        } else if (!strcmp(image, "info")) {
            rc = userland_info();
        } else if (!strcmp(image, "heap")) {
            rc = userland_heap();
        } else if (!strcmp(image, "writefile")) {
            rc = userland_writefile();
        } else if (!strcmp(image, "cat")) {
            rc = userland_cat();
        } else if (!strcmp(image, "ls")) {
            rc = userland_ls();
        } else if (!strcmp(image, "stat")) {
            rc = userland_stat();
        } else if (!strcmp(image, "rm")) {
            rc = userland_rm();
        } else if (!strcmp(image, "dir")) {
            rc = userland_dir();
        } else if (!strcmp(image, "dns")) {
            rc = userland_dns();
        } else if (!strcmp(image, "http")) {
            rc = userland_http();
        } else if (!strcmp(image, "abi")) {
            rc = userland_abi();
        } else if (!strcmp(image, "proc")) {
            rc = userland_proc();
        } else if (userland_fat_run(image) == 0) {
            rc = 0;
        } else {
            kprintf("runelf: unknown image '%s'\n", image);
            kputs("runelf: images: hello info heap writefile cat ls stat rm dir dns http abi proc, or an installed app\n");
            rc = -1;
        }
        if (rc != 0) {
            kputs("runelf: failed to start the ELF image\n");
        }
    } else if (!strcmp(cmd, "pxal")) {
        const char *pargs[8];
        int pn = 0;
        pargs[pn++] = "pxal";
        for (int i = 1; i < argc && pn < 8; i++) pargs[pn++] = argv[i];
        int rc = userland_pxal(pn, pargs);
        if (rc != 0) kprintf("pxal: exited with status %d\n", rc);
    } else if (!strcmp(cmd, "test")) {
        selftest_run();
    } else if (!strcmp(cmd, "panic")) {
        kpanic("panic requested from the shell");
    } else if (!strcmp(cmd, "crash")) {
        kputs("triggering a page fault at 0xDEAD0000...\n");
        volatile u64 *bad = (volatile u64 *)(uintptr_t)0xDEAD0000ULL;
        *bad = 0xBAD0BAD0;
        kputs("...that should not have returned\n");
    } else if (!strcmp(cmd, "reboot")) {
        reboot();
    } else if (!strcmp(cmd, "halt")) {
        kputs("halting.\n");
        halt_forever();
    } else if (!strcmp(cmd, "poweroff") || !strcmp(cmd, "quit") || !strcmp(cmd, "exit")) {
        poweroff();
    } else {
        kprintf_colored(VGA_LIGHT_RED, "unknown command: %s\n", cmd);
        kputs("type 'help' for the command list\n");
    }

    userfs_autosave();
}

void shell_execute_line_to(char *line, console_stream_t *out)
{
    console_stream_t *prev = console_set_stream(out);
    shell_execute_line(line);
    console_set_stream(prev);
}

void shell_run(void)
{
    char line[LINE_MAX];

    kputs("\n");
    for (;;) {
        kprintf_colored(VGA_LIGHT_CYAN, "poternx");
        kprintf("> ");

        int len = 0;
        for (;;) {
            int c = keyboard_getchar();
            if (c == '\n') {
                kputc('\n');
                line[len] = '\0';
                break;
            }
            if (c == '\b') {
                if (len > 0) {
                    len--;
                    kputc('\b');
                }
                continue;
            }
            if (c == 27) {
                continue;
            }
            if (c >= 32 && c < 127 && len < LINE_MAX - 1) {
                line[len++] = (char)c;
                kputc((char)c);
            }
        }

        if (len > 0) {
            shell_execute_line(line);
        }
    }
}
