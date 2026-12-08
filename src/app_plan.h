#ifndef VORAMNIA_APP_PLAN_H
#define VORAMNIA_APP_PLAN_H
#include <stddef.h>
#include <stdint.h>
/* Inspection only. These destinations do not imply a runtime is available. */
enum app_destination { DEST_UNKNOWN, DEST_LINUX, DEST_WINDOWS, DEST_ANDROID, DEST_IOS };
enum app_destination app_destination_for(const unsigned char*,size_t);
#define APP_SEGMENT_LIMIT 16
struct app_segment {uint64_t address,offset,file_size,memory_size;unsigned flags;};
struct app_load_plan {uint64_t entry;unsigned count;struct app_segment segments[APP_SEGMENT_LIMIT];};
/* Restricted static x86-64 ELF preflight. Never maps or executes memory.
   Returns 1 for a supported layout, 0 otherwise; count is zero on failure. */
int app_plan_static_elf(const unsigned char*,size_t,struct app_load_plan*);
/* Restricted fixed-base PE32+ preflight; no imports, TLS or relocations. */
int app_plan_static_pe(const unsigned char*,size_t,struct app_load_plan*);
#endif
