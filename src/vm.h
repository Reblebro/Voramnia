#ifndef VORAMNIA_VM_H
#define VORAMNIA_VM_H
#include <stdint.h>
#include <stddef.h>
#define VM_P 1ULL
#define VM_W 2ULL
#define VM_UC 24ULL
#define VM_LARGE 128ULL
#define VM_ADDR 0x000ffffffffff000ULL
#define VM_LIMIT (1ULL<<47)
struct vm { uint64_t (*pool)[512]; size_t capacity, used; };
int vm_init(struct vm*,uint64_t (*)[512],size_t);
int vm_map(struct vm*,uint64_t,uint64_t,uint64_t);
int vm_map_ro_uc_page(struct vm*,uint64_t);
int vm_lookup(const struct vm*,uint64_t,uint64_t*,uint64_t*);
int vm_firmware_ram(struct vm*,const void*,size_t,size_t);
int vm_wb_identity(const struct vm*,uint64_t,uint64_t);
#endif
