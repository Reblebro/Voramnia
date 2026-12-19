#ifndef VORAMNIA_IWL8265_INIT_RX_H
#define VORAMNIA_IWL8265_INIT_RX_H
#include "iwl8265_rx.h"
#include "iwl8265_command.h"

enum { IWL_INIT_RX_PAGES=128, IWL_INIT_RX_BYTES=(IWL_INIT_RX_PAGES+1)*IWL_RX_PAGE };
struct iwl8265_init_rx {
 uint8_t *memory;
 uint64_t bus;
 uint32_t descriptor_reg,status_reg;
 unsigned next,posted,staged,valid;
 enum iwl8265_alive_state alive; /* Last verified ALIVE, including radio-blocked. */
 struct iwl8265_command *command;
};
struct iwl8265_init_command_buffers {
 void *tx,*nvm;
 size_t tx_bytes,nvm_bytes;
 uint64_t tx_bus;
};
/* Host-tested INIT-only model, not the native boot trial. One distinct
 * page per slot; preparation requires a fresh unexposed DMA window. */
int iwl8265_init_rx_prepare(struct iwl8265_init_rx*,void*,size_t,uint64_t);
/* Prepare the next unused group of eight when at most eight already
 * posted pages remain. Never touch a completed or still-live page. */
int iwl8265_init_rx_stage(struct iwl8265_init_rx*);
/* After DMA sync, verify staged descriptors and return the exclusive
 * write index. Caller must publish once or abort this epoch. */
int iwl8265_init_rx_publish(struct iwl8265_init_rx*,uint32_t*);
/* Locate an INIT ALIVE in already-completed synchronized pages.
 * Match the claimed scheduler base independently before binding the
 * one-command-at-a-time NVM reader. 1 ready, 0 pending, -1 rejected. */
int iwl8265_init_rx_open_commands(struct iwl8265_init_rx*,struct iwl8265_command*,
 const struct iwl8265_fw_profile*,uint32_t,uint32_t,uint32_t,const struct iwl8265_init_command_buffers*);
/* Read SCD only after seeing positive INIT ALIVE in a completed page.
 * The callback independently reads the owned peripheral register. */
int iwl8265_init_rx_open_live_commands(struct iwl8265_init_rx*,struct iwl8265_command*,
 const struct iwl8265_fw_profile*,uint32_t,uint32_t,const struct iwl8265_init_command_buffers*,
 int (*read_scd)(void*,uint32_t*),void*);
#ifdef VORAMNIA_8265_RUNTIME_LAB
/* Same finite receive geometry, but a fresh runtime firmware epoch. */
int iwl8265_init_rx_open_runtime(struct iwl8265_init_rx*,struct iwl8265_command*,
 const struct iwl8265_fw_profile*,uint32_t,uint32_t,const struct iwl8265_init_command_buffers*,
 int (*read_scd)(void*,uint32_t*),void*);
#endif
/* Process each synchronized completed DMA page exactly once. */
enum iwl_nvm_result iwl8265_init_rx_drain(struct iwl8265_init_rx*);
/* Invalidate both sides. Caller still owns all DMA memory and must
 * verify shutdown before releasing it. */
void iwl8265_init_rx_abort(struct iwl8265_init_rx*);
#endif
