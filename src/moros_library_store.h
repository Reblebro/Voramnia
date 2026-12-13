#ifndef MOROS_LIBRARY_STORE_H
#define MOROS_LIBRARY_STORE_H
#include "moros_catalog.h"
/* Independent of filesystem and disk layout. Two equal-size logical banks;
 * each begins with a 512-byte commit header and contains a variable-length
 * snapshot. A host owns the I/O, workspace, and scratch catalog. */
#define MLS_BLOCK 512u
#define MLS_BANK_BLOCKS 507u
#define MLS_PAYLOAD ((MLS_BANK_BLOCKS-1u)*MLS_BLOCK)
typedef struct {
    void *ctx;
    int (*read)(void*,unsigned,void*);
    int (*write)(void*,unsigned,const void*);
    int (*flush)(void*);
} moros_library_io;
/* A restored catalog is a metadata cache, not proof of file existence,
 * entitlement, or execution authorization. Scratch must not alias live.
 * Return 1 success, 0 empty on load, -1 invalid/I/O/insufficient space. */
int moros_library_load(const moros_library_io*,moros_catalog*,moros_catalog*,unsigned char*,size_t,uint64_t*);
int moros_library_save(const moros_library_io*,const moros_catalog*,moros_catalog*,unsigned char*,size_t,uint64_t*);
#endif
