#pragma once

#include "types.h"

void  heap_init(void);
void *kmalloc(size_t size);
void *kzalloc(size_t size);
void  kfree(void *ptr);
void *krealloc(void *ptr, size_t size);

u64 heap_total_bytes(void);
u64 heap_used_bytes(void);
u64 heap_free_bytes(void);
u64 heap_block_count(void);
u64 heap_start(void);
void heap_dump(void);
