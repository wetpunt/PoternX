#include "cpu.h"
#include "console.h"
#include "io.h"
#include "string.h"

static char cpu_vendor_buf[13];
static char cpu_brand_buf[49];
static u32  cpu_max_basic;
static u32  cpu_max_ext;
static u32  cpu_feature_edx;
static u32  cpu_logical;

static inline void cpuid(u32 leaf, u32 sub, u32 *a, u32 *b, u32 *c, u32 *d)
{
    __asm__ volatile("cpuid"
                     : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                     : "a"(leaf), "c"(sub));
}

void cpu_init(void)
{
    u32 a, b, c, d;

    cpuid(0, 0, &cpu_max_basic, &b, &c, &d);
    *(u32 *)&cpu_vendor_buf[0] = b;
    *(u32 *)&cpu_vendor_buf[4] = d;
    *(u32 *)&cpu_vendor_buf[8] = c;
    cpu_vendor_buf[12] = '\0';

    cpuid(1, 0, &a, &b, &c, &d);
    cpu_feature_edx = d;
    cpu_logical = (b >> 16) & 0xFF;

    cpuid(0x80000000u, 0, &cpu_max_ext, &b, &c, &d);
    if (cpu_max_ext >= 0x80000004u) {
        u32 *dst = (u32 *)cpu_brand_buf;
        for (u32 leaf = 0x80000002u; leaf <= 0x80000004u; leaf++) {
            cpuid(leaf, 0, &a, &b, &c, &d);
            *dst++ = a;
            *dst++ = b;
            *dst++ = c;
            *dst++ = d;
        }
        cpu_brand_buf[48] = '\0';
        for (int i = 47; i >= 0 && cpu_brand_buf[i] == ' '; i--) {
            cpu_brand_buf[i] = '\0';
        }
    } else {
        strcpy(cpu_brand_buf, "unknown x86-64 processor");
    }

    /* Enable SSE/SSE2 and x86 exceptions for ring-3 programs.
     * CR4.OSFXSR=bit9, CR4.OSXMMEXCPT=bit10. */
    u64 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9) | (1ULL << 10);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
    __asm__ volatile("fninit");
}

const char *cpu_vendor(void) { return cpu_vendor_buf; }
const char *cpu_brand(void)  { return cpu_brand_buf; }
u32 cpu_logical_count(void)  { return cpu_logical ? cpu_logical : 1; }

int cpu_has_feature(u32 bit)
{
    return (cpu_feature_edx >> bit) & 1;
}

void cpu_print_info(void)
{
    kprintf("CPU        : %s\n", cpu_brand_buf);
    kprintf("Vendor     : %s\n", cpu_vendor_buf);
    kprintf("Logical    : %u CPU(s)\n", cpu_logical_count());
    kprintf("Features   : %s%s%s%s%s%s\n",
            cpu_has_feature(0)  ? "FPU " : "",
            cpu_has_feature(4)  ? "TSC " : "",
            cpu_has_feature(5)  ? "MSR " : "",
            cpu_has_feature(6)  ? "PAE " : "",
            cpu_has_feature(25) ? "SSE " : "",
            cpu_has_feature(26) ? "SSE2" : "");
    kprintf("CPUID      : basic %#x, extended %#x\n", cpu_max_basic, cpu_max_ext);
}
