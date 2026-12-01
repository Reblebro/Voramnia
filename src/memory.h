#ifndef VORAMNIA_MEMORY_H
#define VORAMNIA_MEMORY_H
#include <stdint.h>
#include <stddef.h>
#define PAGE_SIZE 4096ULL
#define MAX_RANGES 512
#define MAX_ALLOCATIONS 1024
struct mem_range {uint64_t base,pages;};
struct physmem {struct mem_range free[MAX_RANGES]; size_t count; struct mem_range owned[MAX_ALLOCATIONS]; size_t owned_count; uint64_t total_pages,free_pages;};
/* Only UEFI ConventionalMemory is eligible. All other descriptors remain reserved. */
int phys_init(struct physmem*,const void*,size_t,size_t,uint64_t,uint64_t);
uint64_t phys_alloc(struct physmem*,uint64_t,uint64_t);
int phys_free(struct physmem*,uint64_t,uint64_t);
#endif
