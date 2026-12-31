#pragma once

#include "types.h"
#include "bootinfo.h"

#define PAGE_SIZE 4096ULL
#define MAX_PAGES 262144ULL          /* 1 GiB, covered by the identity map */

void pmm_init(const pot_bootinfo_t *bi);
u64  pmm_alloc_page(void);
u64  pmm_alloc_pages(u64 count);
u64  pmm_alloc_pages_aligned(u64 count, u64 align);
void pmm_free_page(u64 addr);
void pmm_free_pages(u64 addr, u64 count);

u64 pmm_total_pages(void);
u64 pmm_used_pages(void);
u64 pmm_free_pages_count(void);
u64 pmm_total_bytes(void);
u64 pmm_used_bytes(void);
u64 pmm_highest_address(void);

int pmm_page_is_used(u64 index);
