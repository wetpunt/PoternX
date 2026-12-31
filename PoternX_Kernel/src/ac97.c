#include "ac97.h"
#include "console.h"
#include "io.h"
#include "pci.h"
#include "pit.h"
#include "pmm.h"
#include "string.h"

/* Native Audio Mixer (BAR0, I/O): codec register offsets, all u16. */
#define NAM_RESET        0x00u
#define NAM_MASTER_VOL   0x02u
#define NAM_PCM_OUT_VOL  0x18u
#define NAM_POWERDOWN    0x26u
#define NAM_EXT_CTRL     0x2Au
#define NAM_DAC_RATE     0x2Cu
#define NAM_VENDOR_ID1   0x7Cu
#define NAM_VENDOR_ID2   0x7Eu

#define EACS_VRA         0x0001u   /* variable rate audio enable */

/* Native Audio Bus Master (BAR1, I/O): PCM-out stream block at 0x10. */
#define PO_BDBAR         0x10u     /* u32 buffer descriptor list base */
#define PO_CIV           0x14u     /* u8  current index (RO) */
#define PO_LVI           0x15u     /* u8  last valid index */
#define PO_SR            0x16u     /* u16 status */
#define PO_PICB          0x18u     /* u16 position in current buffer (RO) */
#define PO_PIV           0x1Au     /* u8  previous index (RO) */
#define PO_CR            0x1Bu     /* u8  control */

#define SR_DCH           0x0001u   /* descriptor chain halted (RO) */
#define SR_CELV          0x0002u   /* current == last valid (RO) */
#define SR_LVBCI         0x0004u   /* last valid buffer completion */
#define SR_BCIS          0x0008u   /* buffer completion interrupt */
#define SR_FIFOE         0x0010u   /* FIFO error */
#define SR_CLEAR_MASK    (SR_LVBCI | SR_BCIS | SR_FIFOE)

#define CR_RPBM          0x01u     /* run playback bus master */
#define CR_RR            0x02u     /* reset registers */
#define CR_IOCE          0x10u     /* interrupt on completion enable */

#define BD_IOC           (1u << 31) /* interrupt on completion */
#define BD_BUP           (1u << 30) /* buffer underrun policy: repeat last */

#define BDL_MAX_ENTRIES  32u
#define CHUNK_FRAMES     16384u    /* 32768 samples, fits the u16 length */

typedef struct {
    u32 addr;          /* physical buffer address */
    u32 ctl_len;       /* IOC|BUP | sample count (u16 samples, not bytes) */
} ac97_bd_t;

static u16 s_nam;
static u16 s_nabm;
static int s_ready;
static u16 s_codec1;
static u16 s_codec2;
static u64 s_bdl;              /* one page: BDL_MAX_ENTRIES descriptors */

static u16 nam_rd(u32 off)
{
    return inw((u16)(s_nam + off));
}

static void nam_wr(u32 off, u16 value)
{
    outw((u16)(s_nam + off), value);
}

static u16 po_sr(void)
{
    return inw((u16)(s_nabm + PO_SR));
}

static void po_sr_clear(u16 mask)
{
    outw((u16)(s_nabm + PO_SR), mask);
}

static void po_stop(void)
{
    outb((u16)(s_nabm + PO_CR), 0);
    po_sr_clear((u16)SR_CLEAR_MASK);
}

int ac97_available(void)
{
    return s_ready;
}

void ac97_init(void)
{
    pci_dev_t dev;

    if (!pci_find(0x8086, 0x2415, &dev) &&
        !pci_find_class(0x040100, &dev)) {
        kputs("ac97: no AC97 audio device\n");
        return;
    }
    pci_enable(&dev);            /* I/O space + bus mastering */

    s_nam  = (u16)pci_bar(&dev, 0);
    s_nabm = (u16)pci_bar(&dev, 1);
    if (!s_nam || !s_nabm) {
        kputs("ac97: controller has no I/O BARs\n");
        return;
    }

    s_bdl = pmm_alloc_page();
    if (!s_bdl) {
        kputs("ac97: cannot allocate descriptor memory\n");
        return;
    }
    memset((void *)(uintptr_t)s_bdl, 0, PAGE_SIZE);

    /* Codec cold reset, then wait for the vendor IDs to answer. */
    nam_wr(NAM_RESET, 0);
    pit_sleep_ms(50);
    u64 deadline = pit_ticks() + 100;   /* 1 s at 100 Hz */
    s_codec1 = nam_rd(NAM_VENDOR_ID1);
    while ((s_codec1 == 0 || s_codec1 == 0xFFFF) && pit_ticks() < deadline) {
        cpu_relax();
        s_codec1 = nam_rd(NAM_VENDOR_ID1);
    }
    if (s_codec1 == 0 || s_codec1 == 0xFFFF) {
        kputs("ac97: codec did not come up\n");
        return;
    }
    s_codec2 = nam_rd(NAM_VENDOR_ID2);

    /* Power the analog/DAC sections up (PR bits are status-only on
     * some emulations; writing 0 is the standard request). */
    nam_wr(NAM_POWERDOWN, 0x0000);

    /* Variable-rate mode so the 48 kHz DAC rate register sticks. */
    nam_wr(NAM_EXT_CTRL, (u16)(nam_rd(NAM_EXT_CTRL) | EACS_VRA));
    nam_wr(NAM_DAC_RATE, (u16)AC97_RATE_HZ);

    /* Unmute master and PCM-out at full level (0 = no attenuation). */
    nam_wr(NAM_MASTER_VOL, 0x0000);
    nam_wr(NAM_PCM_OUT_VOL, 0x0000);

    /* Reset the PCM-out bus-master stream to a known halted state. */
    outb((u16)(s_nabm + PO_CR), CR_RR);
    po_sr_clear((u16)SR_CLEAR_MASK);
    outb((u16)(s_nabm + PO_LVI), 0);

    s_ready = 1;
    kprintf("ac97: Intel 82801AA ready (NAM %#x, NABM %#x, codec %#x:%#x)\n",
            s_nam, s_nabm, s_codec1, s_codec2);
}

/* sin(2*pi*k/64) * 12000 for k = 0..16 (one quadrant), integer only. */
static const i16 s_sine_q[17] = {
    0, 1176, 2341, 3484, 4592, 5657, 6666, 7610, 8485,
    9272, 9973, 10588, 11085, 11480, 11771, 11943, 12000
};

static i16 sine64(u32 phase)
{
    u32 q = (phase >> 4) & 3u;
    u32 r = phase & 15u;
    i32 v = s_sine_q[(q & 1u) ? 16u - r : r];
    return (i16)((q >= 2u) ? -v : v);
}

int ac97_play_tone(u32 hz, u32 ms)
{
    if (!s_ready) return -1;
    if (hz < 20) hz = 20;
    if (hz > 20000) hz = 20000;
    if (ms < 10) ms = 10;
    if (ms > 5000) ms = 5000;

    u32 frames = (AC97_RATE_HZ * ms) / 1000u;
    u64 bytes = (u64)frames * 4u;                 /* stereo i16 */
    u64 pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    u64 buf = pmm_alloc_pages(pages);
    if (!buf) return -2;

    /* Render the tone: same sine on both channels. */
    i16 *pcm = (i16 *)(uintptr_t)buf;
    for (u32 i = 0; i < frames; i++) {
        u32 phase = (u32)(((u64)i * hz * 64u) / AC97_RATE_HZ) & 63u;
        i16 v = sine64(phase);
        pcm[2u * i] = v;
        pcm[2u * i + 1u] = v;
    }

    /* Chain buffer descriptors, CHUNK_FRAMES at a time. */
    volatile ac97_bd_t *bd = (volatile ac97_bd_t *)(uintptr_t)s_bdl;
    u32 entries = 0;
    u32 done = 0;
    while (done < frames && entries < BDL_MAX_ENTRIES) {
        u32 chunk = frames - done;
        if (chunk > CHUNK_FRAMES) chunk = CHUNK_FRAMES;
        bd[entries].addr = (u32)(buf + (u64)done * 4u);
        bd[entries].ctl_len = chunk * 2u;         /* samples, not bytes */
        if (done + chunk >= frames) bd[entries].ctl_len |= BD_IOC;
        entries++;
        done += chunk;
    }
    if (done < frames) {
        pmm_free_pages(buf, pages);
        return -2;
    }

    outb((u16)(s_nabm + PO_CR), CR_RR);           /* stream reset */
    po_sr_clear((u16)SR_CLEAR_MASK);
    outl((u16)(s_nabm + PO_BDBAR), (u32)s_bdl);
    outb((u16)(s_nabm + PO_LVI), (u8)(entries - 1));
    outb((u16)(s_nabm + PO_CR), CR_RPBM | CR_IOCE);

    /* Poll for completion of the last buffer. The slack covers the
     * (possibly nonexistent) host audio backend draining at its own
     * pace; headless "none" backends complete in near real time. */
    u64 deadline = pit_ticks() + (ms / 10u) + 400;   /* ms + 4 s slack */
    int completed = 0;
    while (pit_ticks() < deadline) {
        u16 sr = po_sr();
        if (sr & (SR_BCIS | SR_LVBCI | SR_DCH)) {
            completed = 1;
            break;
        }
        cpu_relax();
    }
    po_stop();
    pmm_free_pages(buf, pages);
    return completed ? 0 : -2;
}

void ac97_print_status(void)
{
    if (!s_ready) {
        kputs("sound: no AC97 device (PC speaker beep only)\n");
        return;
    }
    kprintf("sound: AC97 codec %#x:%#x, DAC %u Hz stereo i16\n",
            s_codec1, s_codec2, (u32)AC97_RATE_HZ);
}
