#include "selftest.h"
#include "console.h"
#include "pmm.h"
#include "heap.h"
#include "string.h"

static int tests_passed;
static int tests_failed;
static int verbose;

static void check(const char *name, int ok)
{
    if (ok) {
        tests_passed++;
    } else {
        tests_failed++;
    }
    if (verbose) {
        kprintf_colored(ok ? VGA_LIGHT_GREEN : VGA_LIGHT_RED,
                        "  [ %s ] %s\n", ok ? " OK " : "FAIL", name);
    }
}

static void run_tests(int show)
{
    verbose = show;
    tests_passed = 0;
    tests_failed = 0;

    if (show) {
        kprintf_colored(VGA_LIGHT_CYAN, "\nPoternX self-test\n");
        kputs("  ------------------------------------------\n");
    }

    /* physical page allocator */
    u64 a = pmm_alloc_page();
    u64 b = pmm_alloc_page();
    check("pmm: allocate two pages", a != 0 && b != 0 && a != b);
    check("pmm: pages are 4K aligned", (a & 0xFFF) == 0 && (b & 0xFFF) == 0);

    if (a) {
        volatile u64 *p = (volatile u64 *)(uintptr_t)a;
        *p = 0x1122334455667788ULL;
        check("pmm: write/read through identity map", *p == 0x1122334455667788ULL);
    } else {
        check("pmm: write/read through identity map", 0);
    }
    pmm_free_page(a);
    pmm_free_page(b);

    u64 c = pmm_alloc_pages(4);
    check("pmm: allocate 4 contiguous pages", c != 0 && (c & 0xFFF) == 0);
    pmm_free_pages(c, 4);

    /* heap allocator */
    void *x = kmalloc(64);
    void *y = kmalloc(128);
    check("heap: two allocations", x != NULL && y != NULL && x != y);

    if (x) {
        memset(x, 0xAB, 64);
        u8 *bytes = (u8 *)x;
        int ok = 1;
        for (int i = 0; i < 64; i++) {
            if (bytes[i] != 0xAB) {
                ok = 0;
                break;
            }
        }
        check("heap: pattern survives", ok);
    } else {
        check("heap: pattern survives", 0);
    }

    kfree(x);
    void *z = kmalloc(32);
    check("heap: freed block is reused", z == x);
    kfree(z);
    kfree(y);

    void *r = krealloc(NULL, 100);
    check("heap: krealloc(NULL, n)", r != NULL);
    r = krealloc(r, 4096);
    check("heap: krealloc grows", r != NULL);
    kfree(r);

    if (show) {
        kputs("  ------------------------------------------\n");
        kprintf_colored(tests_failed ? VGA_LIGHT_RED : VGA_LIGHT_GREEN,
                        "  %d passed, %d failed\n\n", tests_passed, tests_failed);
    } else {
        kprintf_colored(tests_failed ? VGA_LIGHT_RED : VGA_LIGHT_GREEN,
                        "  self-test: %d passed, %d failed\n",
                        tests_passed, tests_failed);
    }
}

void selftest_run(void)
{
    run_tests(1);
}

int selftest_quick(void)
{
    run_tests(0);
    return tests_failed == 0;
}
