#include "heap.h"
#include "pmm.h"
#include "string.h"
#include "console.h"
#include "panic.h"

#define HEAP_MAGIC 0x504F5421u

typedef struct block {
    u64 size;
    struct block *next;
    u32 free;
    u32 magic;
    u64 pad;
} block_t;

static block_t *head;
static u64 heap_phys_start;
static u64 heap_size;

void heap_init(void)
{
    u64 pages = 4096;                      /* 16 MiB: desktop caches */
    u64 phys = pmm_alloc_pages(pages);

    if (!phys) {
        pages = 2048;
        phys = pmm_alloc_pages(pages);
    }
    if (!phys) {
        pages = 1024;
        phys = pmm_alloc_pages(pages);
    }
    if (!phys) {
        pages = 256;
        phys = pmm_alloc_pages(pages);
    }
    if (!phys) {
        pages = 64;
        phys = pmm_alloc_pages(pages);
    }
    if (!phys) {
        kpanic("heap: unable to reserve physical memory");
    }

    heap_phys_start = phys;
    heap_size = pages * PAGE_SIZE;

    head = (block_t *)(uintptr_t)phys;
    head->size = heap_size - sizeof(block_t);
    head->next = NULL;
    head->free = 1;
    head->magic = HEAP_MAGIC;
    head->pad = 0;
}

void *kmalloc(size_t size)
{
    if (size == 0 || !head) {
        return NULL;
    }
    /* Check for overflow before alignment */
    if (size > SIZE_MAX - 15) {
        return NULL;
    }
    size = (size + 15) & ~(size_t)15;

    u64 guard = 0;
    for (block_t *b = head; b; b = b->next) {
        if (++guard > 65536) {
            kpanic("heap: block list cycle detected in kmalloc()");
        }
        if (b->magic != HEAP_MAGIC) {
            kpanic("heap: corrupted block header at %p", (void *)b);
        }
        if (!b->free || b->size < size) {
            continue;
        }
        if (b->size >= size + sizeof(block_t) + 16) {
            block_t *next = (block_t *)((u8 *)(b + 1) + size);
            next->size = b->size - size - sizeof(block_t);
            next->next = b->next;
            next->free = 1;
            next->magic = HEAP_MAGIC;
            next->pad = 0;
            b->size = size;
            b->next = next;
        }
        b->free = 0;
        return (void *)(b + 1);
    }
    return NULL;
}

void *kzalloc(size_t size)
{
    void *p = kmalloc(size);
    if (p) {
        memset(p, 0, size);
    }
    return p;
}

void kfree(void *ptr)
{
    if (!ptr) {
        return;
    }
    block_t *b = ((block_t *)ptr) - 1;
    if (b->magic != HEAP_MAGIC) {
        kpanic("heap: kfree() on invalid pointer %p", ptr);
    }
    b->free = 1;

    if (b->next && b->next->free) {
        block_t *next = b->next;
        b->size += sizeof(block_t) + next->size;
        b->next = next->next;
    }

    u64 guard = 0;
    block_t *prev = head;
    while (prev && prev->next != b) {
        prev = prev->next;
        if (++guard > 65536) {
            kpanic("heap: block list cycle detected in kfree()");
        }
    }
    if (prev && prev != b && prev->free) {
        prev->size += sizeof(block_t) + b->size;
        prev->next = b->next;
    }
}

void *krealloc(void *ptr, size_t size)
{
    if (!ptr) {
        return kmalloc(size);
    }
    if (size == 0) {
        kfree(ptr);
        return NULL;
    }
    block_t *b = ((block_t *)ptr) - 1;
    if (b->size >= size) {
        return ptr;
    }
    void *fresh = kmalloc(size);
    if (!fresh) {
        return NULL;
    }
    memcpy(fresh, ptr, MIN(b->size, size));
    kfree(ptr);
    return fresh;
}

static void heap_stats(u64 *used, u64 *free_bytes, u64 *blocks)
{
    *used = 0;
    *free_bytes = 0;
    *blocks = 0;
    for (block_t *b = head; b; b = b->next) {
        (*blocks)++;
        if (b->free) {
            *free_bytes += b->size;
        } else {
            *used += b->size;
        }
    }
}

u64 heap_total_bytes(void) { return heap_size; }
u64 heap_start(void)       { return heap_phys_start; }

u64 heap_used_bytes(void)
{
    u64 used, free_bytes, blocks;
    heap_stats(&used, &free_bytes, &blocks);
    return used;
}

u64 heap_free_bytes(void)
{
    u64 used, free_bytes, blocks;
    heap_stats(&used, &free_bytes, &blocks);
    return free_bytes;
}

u64 heap_block_count(void)
{
    u64 used, free_bytes, blocks;
    heap_stats(&used, &free_bytes, &blocks);
    return blocks;
}

void heap_dump(void)
{
    u64 used, free_bytes, blocks;
    heap_stats(&used, &free_bytes, &blocks);
    kprintf("heap @ %p, %llu KiB total, %llu KiB used, %llu blocks\n",
            (void *)(uintptr_t)heap_phys_start, heap_size / 1024,
            used / 1024, blocks);

    int shown = 0;
    for (block_t *b = head; b && shown < 16; b = b->next, shown++) {
        kprintf("  [%d] %p size=%llu %s\n", shown, (void *)b,
                b->size, b->free ? "free" : "used");
    }
    if (shown >= 16) {
        kputs("  ...\n");
    }
}
