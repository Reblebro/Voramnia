#ifndef VORAMNIA_IWL8265_NATIVE_DMA_H
#define VORAMNIA_IWL8265_NATIVE_DMA_H
#include "dmar_guard.h"
#include "iwl8265_boot_core.h"
#include "memory.h"
/* One extra coherent page for the legacy Keep Warm engine. It is part of
 * the same owned extent and cannot be freed before verified DMA shutdown. */
enum { IWL_NATIVE_WARM_OFFSET=IWL_RX_BYTES+IWL8265_CHUNK_MAX,
       IWL_NATIVE_DMA_BYTES=IWL_NATIVE_WARM_OFFSET+PAGE_SIZE };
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
#ifdef VORAMNIA_8265_COMMAND_LAB
#include "iwl8265_init_session.h"
/* Same physical allocator and one contiguous, quarantinable lease.
 * The separately reserved private CPU NVM never lies in this range. */
enum {
 IWL_NATIVE_COMMAND_STAGE=IWL_INIT_RX_BYTES,
 IWL_NATIVE_COMMAND_WARM=IWL_NATIVE_COMMAND_STAGE+IWL8265_CHUNK_MAX,
 IWL_NATIVE_COMMAND_TX=IWL_NATIVE_COMMAND_WARM+PAGE_SIZE,
 IWL_NATIVE_COMMAND_BC=IWL_NATIVE_COMMAND_TX+IWL_CMD_ARENA_BYTES,
 IWL_NATIVE_COMMAND_BYTES=IWL_NATIVE_COMMAND_BC+IWL_CMD_BC_BYTES
};
_Static_assert(IWL_NATIVE_COMMAND_BYTES%PAGE_SIZE==0,"whole mapped reservation");
enum iwl_init_session_result iwl8265_native_init_once(struct iwl8265_native_dma*,
 struct iwl8265_init_session*,const struct iwl8265_init_ops*,const void*,size_t,
 struct iwl8265_scan_board*);
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
#include "iwl8265_runtime_session.h"
enum {
 IWL_NATIVE_RUNTIME_BC=IWL_NATIVE_COMMAND_TX+IWL_CMD_RT_BYTES,
 IWL_NATIVE_RUNTIME_CSS=IWL_NATIVE_RUNTIME_BC+IWL_CMD_BC_BYTES,
 IWL_NATIVE_RUNTIME_BLOCKS=(IWL_NATIVE_RUNTIME_CSS+IWL_PG_PAGE+IWL_PG_BLOCK-1)&~(IWL_PG_BLOCK-1),
 IWL_NATIVE_RUNTIME_BYTES=IWL_NATIVE_RUNTIME_BLOCKS+IWL_PG_BLOCKS*IWL_PG_BLOCK
};
_Static_assert(IWL_NATIVE_RUNTIME_BYTES%IWL_PG_BLOCK==0,"naturally aligned runtime extent");
enum iwl_runtime_result iwl8265_native_runtime_once(struct iwl8265_native_dma*,
 struct iwl8265_runtime_session*,struct iwl8265_init_session*,const struct iwl8265_init_ops*,
 const void*,size_t);
#endif
#endif
