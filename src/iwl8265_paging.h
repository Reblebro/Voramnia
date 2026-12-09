#ifndef VORAMNIA_IWL8265_PAGING_H
#define VORAMNIA_IWL8265_PAGING_H
#include "iwl8265_fw_profile.h"

enum {
 IWL_PG_PAGE=4096,IWL_PG_BLOCK=32768,IWL_PG_DATA_BYTES=0x27000,
 IWL_PG_BLOCKS=5,IWL_PG_WINDOWS=IWL_PG_BLOCKS+1,IWL_PG_CMD_BYTES=144
};
enum iwl_pg_phase {IWL_PG_FAILED,IWL_PG_STAGED,IWL_PG_PENDING,IWL_PG_READY};
struct iwl_pg_dma {void *host;uint64_t bus;size_t bytes;};
struct iwl8265_pager {
 struct iwl_pg_dma window[IWL_PG_WINDOWS];
 const uint8_t* source;
 size_t source_bytes;
 uint64_t adapter,epoch;
 uint32_t css_off,data_off;
 enum iwl_pg_phase phase;
};
/* Only for freshly reserved, disjoint coherent DMA windows, not still
 * owned by firmware. Holds the source until this runtime boot is done. */
int iwl8265_paging_prepare(struct iwl8265_pager*,const void*,size_t,const struct iwl8265_fw_profile*,
 const struct iwl_pg_dma[IWL_PG_WINDOWS],uint64_t adapter,uint64_t runtime_epoch);
/* No I/O. Caller must have verified runtime ALIVE and synchronized the
 * window to the device before sending this exact wide 0x4f payload. */
int iwl8265_paging_payload(struct iwl8265_pager*,uint64_t adapter,uint64_t epoch,
 int alive_and_synced,uint8_t[IWL_PG_CMD_BYTES]);
int iwl8265_paging_ack(struct iwl8265_pager*,uint64_t adapter,uint64_t epoch,int accepted);
int iwl8265_paging_ready(const struct iwl8265_pager*,uint64_t adapter,uint64_t epoch);
/* Invalidate the model, not the actual DMA mappings. Do not free any
 * published pages before independently verified hardware shutdown. */
void iwl8265_paging_abort(struct iwl8265_pager*);
#endif
