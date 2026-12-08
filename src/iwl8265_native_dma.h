#ifndef VORAMNIA_IWL8265_NATIVE_DMA_H
#define VORAMNIA_IWL8265_NATIVE_DMA_H
#include "dmar_guard.h"
#include "iwl8265_boot_core.h"
#include "memory.h"
/* Verify the exact RAM view without reading or writing it. */
typedef void* (*iwl_dma_cpu_view)(void*,uint64_t,size_t);
struct iwl8265_native_dma {
 struct physmem*mem;
 const struct dmar_guard*dmar;
 dmar_read_regs regs;
 iwl_dma_cpu_view view; /* Future VM backend must confirm the exact identity-mapped WB pages. */
 void*ctx;
 uint64_t base;
 void*cpu;
 unsigned consumed,live;
};
enum iwl8265_boot_result iwl8265_native_boot_once(
 struct iwl8265_native_dma*,const struct iwl8265_boot_ops*,const void*,size_t);
#endif
