#ifndef VORAMNIA_IWL8265_COMMAND_H
#define VORAMNIA_IWL8265_COMMAND_H
#include "iwl8265_nvm.h"
#ifdef VORAMNIA_8265_CAL_LAB
#include "iwl8265_calibration.h"
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
#include "iwl8265_survey_transport.h"
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
#include "iwl8265_join_transport.h"
#endif

enum {
 IWL_CMD_SLOTS=256, IWL_CMD_TFD_BYTES=128, IWL_CMD_RING_BYTES=IWL_CMD_SLOTS*IWL_CMD_TFD_BYTES,
 IWL_CMD_LIMIT=64, IWL_CMD_STRIDE=64, IWL_CMD_ARENA_BYTES=IWL_CMD_RING_BYTES+IWL_CMD_LIMIT*IWL_CMD_STRIDE,
 IWL_CMD_SCD_END=0x820,
 IWL_CMD_RT_STRIDE=2304, IWL_CMD_RT_BYTES=IWL_CMD_RING_BYTES+IWL_CMD_LIMIT*IWL_CMD_RT_STRIDE
};
enum iwl_cmd_state { IWL_CMD_FAILED, IWL_CMD_IDLE, IWL_CMD_STAGED, IWL_CMD_PENDING, IWL_CMD_DONE, IWL_CMD_CAL_WAIT };
struct iwl8265_command {
 struct iwl_nvm_reader nvm;
 uint8_t *arena;
 uint64_t bus;
 uint32_t scheduler_sram, ring_base_units;
 unsigned producer;
 size_t arena_bytes;
 unsigned stride;
 enum iwl_cmd_state state;
#ifdef VORAMNIA_8265_CAL_LAB
 struct iwl8265_calibration *cal;
 uint32_t cal_ticket;
 uint8_t cal_op,cal_len,cal_payload[12];
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
 struct iwl8265_pager *pager;
 uint64_t adapter,epoch;
 uint16_t runtime_bytes;
 uint8_t runtime,op,group,runtime_hash[32];
#ifdef VORAMNIA_8265_SURVEY_LAB
 struct iwl8265_survey_transport *survey;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 struct iwl8265_join_transport *join;
#endif
#endif
#endif
};
/* INIT only, host model. arena is a fresh unexposed 4K-aligned coherent
 * TX window, disjoint from the private result buffer and all other DMA.
 * prph_scd is an independently acquired SCD_SRAM_BASE_ADDR readback;
 * [sram_start,sram_end) is the platform-validated device SRAM window.
 * No MMIO, RF, descriptor reuse, or reclamation is performed here. */
int iwl8265_command_begin(struct iwl8265_command*,unsigned,const struct iwl8265_fw_profile*,
 const void*,size_t,uint32_t,uint32_t,uint32_t,void*,size_t,uint64_t,void*,size_t);
#ifdef VORAMNIA_8265_CAL_LAB
/* One-way transition on the still-live INIT queue after NVM completes.
 * Subsequent commands are only INIT antenna and PHY calibration. */
int iwl8265_command_calibrate(struct iwl8265_command*,struct iwl8265_calibration*);
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
/* Bind the still-live runtime queue to the independently attested
 * prior INIT stop. Only paging, antennas, replay and PHY are allowed. */
int iwl8265_command_runtime(struct iwl8265_command*,struct iwl8265_pager*,
 struct iwl8265_calibration*,uint64_t adapter,uint64_t epoch,unsigned flags);
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
int iwl8265_command_survey(struct iwl8265_command*,struct iwl8265_survey_transport*);
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
int iwl8265_command_join(struct iwl8265_command*,struct iwl8265_join_transport*);
#endif
/* Stage one whitelisted request; never accept caller-supplied wire bytes. */
int iwl8265_command_stage(struct iwl8265_command*);
/* Hand the exact next pointer to the transport only after output sync.
 * Caller must not feed replies unless it actually rang the doorbell.
 * Failure to post or verify the write aborts the epoch, not a retry. */
int iwl8265_command_post(struct iwl8265_command*,uint32_t*);
/* Single complete FH packet from a synchronized RX snapshot. */
enum iwl_nvm_result iwl8265_command_reply(struct iwl8265_command*,const void*,size_t);
/* Dispatch one complete synchronized legacy RX page, including every
 * packed FH frame. This does not replenish live receive buffers. */
enum iwl_nvm_result iwl8265_command_rx_page(struct iwl8265_command*,const void*,size_t);
/* Timeout/transport fault is sticky. Caller must still stop and verify
 * DMA/engines before freeing any ring or command memory. */
void iwl8265_command_abort(struct iwl8265_command*);
#endif
