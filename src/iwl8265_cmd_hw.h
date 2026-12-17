#ifndef VORAMNIA_IWL8265_CMD_HW_H
#define VORAMNIA_IWL8265_CMD_HW_H
#include "iwl8265_init_rx.h"
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
#include "iwl8265_join_transport.h"
#endif

enum { IWL_CMD_BC_BYTES=5*4096 };
enum iwl_cmd_space { IWL_CMD_MMIO,IWL_CMD_PRPH,IWL_CMD_SRAM };
enum iwl_cmd_hw_phase { IWL_CMD_HW_FAILED,IWL_CMD_HW_ACTIVE,IWL_CMD_HW_QUIET };
enum iwl_cmd_sync { IWL_CMD_TO_DEVICE,IWL_CMD_FROM_DEVICE };
struct iwl8265_cmd_hw_io {
 void*ctx;
 /* All calls refer to the same exclusive adapter and generation. The
    backend owns PCIe identity/route/DMA guards, clock and MAC lease. */
 int (*guard)(void*,uint64_t);
 int (*hold)(void*,uint64_t);
 int (*release)(void*);
 int (*read)(void*,enum iwl_cmd_space,uint32_t,uint32_t*);
 int (*write)(void*,enum iwl_cmd_space,uint32_t,uint32_t);
 int (*sync)(void*,enum iwl_cmd_sync);
 int (*delay)(void*,unsigned);
 /* No BAR accesses here: attempt exact bus-master containment on loss
    of trust. Even verified BME off cannot release the DMA reservation. */
 int (*contain)(void*,uint64_t);
};
struct iwl8265_cmd_hw {
 const struct iwl8265_cmd_hw_io*io;
 struct iwl8265_init_rx*rx;
 struct iwl8265_command*cmd;
 uint64_t epoch,bc_bus;
 enum iwl_cmd_hw_phase phase;
 unsigned held,contained;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 struct iwl8265_join_transport *join;
 uint8_t *join_ring[2],*join_frames;
 uint64_t join_ring_bus[2],join_frames_bus;
 unsigned join_wr[2],join_rd[2],join_tx_count,join_ready;
#endif
};
/* Post-INIT-ALIVE register transport, tested with a model only. A
 * synchronized, pre-published RX queue and its command codec must
 * already agree on their generation. No automatic hardware start. */
int iwl8265_cmd_hw_open(struct iwl8265_cmd_hw*,const struct iwl8265_cmd_hw_io*,
 struct iwl8265_init_rx*,uint64_t epoch,void*bc,size_t bc_size,uint64_t bc_bus);
/* Publish one whitelisted INIT request, never an arbitrary host command. */
int iwl8265_cmd_hw_issue(struct iwl8265_cmd_hw*);
#ifdef VORAMNIA_8265_CAL_LAB
/* Keep RX ahead of asynchronous calibration without issuing another TX. */
int iwl8265_cmd_hw_refill_cal(struct iwl8265_cmd_hw*);
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
/* Bind the free 128 KiB stage window as queues 4/5 rings and frame memory. */
int iwl8265_cmd_hw_join_bind(struct iwl8265_cmd_hw*,struct iwl8265_join_transport*,
 void*,size_t,uint64_t);
/* Publish one bounded management/data frame on queue 4 or 5. */
int iwl8265_cmd_hw_join_tx(struct iwl8265_cmd_hw*);
#endif
enum iwl_nvm_result iwl8265_cmd_hw_poll(struct iwl8265_cmd_hw*);
/* Close or abort after bounded timeout. QUIET means only our command
 * TX channel stopped. The caller must still verify full TX/RX, clocks
 * and bus mastering off before reclaiming any exposed memory. */
int iwl8265_cmd_hw_close(struct iwl8265_cmd_hw*);
void iwl8265_cmd_hw_abort(struct iwl8265_cmd_hw*);
#endif
