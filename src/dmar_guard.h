#ifndef VORAMNIA_DMAR_GUARD_H
#define VORAMNIA_DMAR_GUARD_H
#include <stddef.h>
#include <stdint.h>
enum { DMAR_MAX_UNITS=8,DMAR_MAX_RESERVED=24 };
struct dmar_region {uint64_t begin,end;}; /* end exclusive */
struct dmar_guard {
 uint64_t regs[DMAR_MAX_UNITS];
 struct dmar_region reserved[DMAR_MAX_RESERVED];
 unsigned units,regions,valid,require_translation,segment0_covered;
};
enum dmar_identity {DMAR_UNKNOWN=0, DMAR_IDENTITY, DMAR_ACTIVE, DMAR_POLICY, DMAR_PARTIAL};
typedef int (*dmar_read_regs)(void*,uint64_t,unsigned,uint32_t*);
int dmar_guard_parse(struct dmar_guard*,const void*,size_t);
enum dmar_identity dmar_guard_identity(const struct dmar_guard*,dmar_read_regs,void*);
int dmar_guard_exclusion(const struct dmar_guard*,uint64_t,uint64_t,uint64_t*);
#endif
