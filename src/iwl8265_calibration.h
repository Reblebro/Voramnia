#ifndef VORAMNIA_IWL8265_CALIBRATION_H
#define VORAMNIA_IWL8265_CALIBRATION_H
#include "iwl8265_scan.h"
#include "iwl8265_paging.h"

enum {
 IWL_CAL_PAPD_GROUPS=16,IWL_CAL_TXP_GROUPS=32,
 IWL_CAL_RECORDS=2+IWL_CAL_PAPD_GROUPS+IWL_CAL_TXP_GROUPS,
 IWL_CAL_MAX_RECORD=2048,IWL_CAL_STORE=32768
};
enum {
 IWL_CAL_INIT_ALIVE=1,IWL_CAL_INIT_NVM=2,IWL_CAL_INIT_RF=4,IWL_CAL_INIT_OK=7,
 IWL_CAL_INIT_STOPPED=1,IWL_CAL_RUNTIME_ALIVE=2,IWL_CAL_RUNTIME_RF=4,IWL_CAL_RUNTIME_OK=7
};
enum iwl_cal_phase { IWL_CAL_FAILED,IWL_CAL_INIT_ANT,IWL_CAL_INIT_PHY,IWL_CAL_COLLECT,
 IWL_CAL_SEALED,IWL_CAL_RT_ANT,IWL_CAL_REPLAY,IWL_CAL_RT_PHY,IWL_CAL_READY };
struct iwl_cal_record {uint16_t type,len,offset;};
struct iwl_cal_command {
 uint8_t payload[IWL_CAL_MAX_RECORD+4];
 uint32_t ticket;
 uint16_t bytes;
 uint8_t opcode; /* narrow legacy header, group zero; transport owns wire sequence */
};
struct iwl8265_calibration {
 struct iwl_cal_record record[IWL_CAL_RECORDS];
 uint8_t data[IWL_CAL_STORE];
 struct iwl8265_calibration_trigger init,runtime;
 uint64_t adapter,epoch,board_channels;
 uint32_t phy,tx_ant,ticket;
 unsigned used,papd,txp,cursor,pending,phy_ok,init_done;
 enum iwl_cal_phase phase;
};
/* Codec for a trusted driver, not linked to real hardware. Flags attest
 * prerequisites checked by that driver; adapter and epoch must be local. */
int iwl8265_cal_init(struct iwl8265_calibration*,const struct iwl8265_fw_profile*,
 const struct iwl8265_scan_board*,uint64_t adapter,uint64_t epoch,unsigned flags);
int iwl8265_cal_next(struct iwl8265_calibration*,struct iwl_cal_command*);
int iwl8265_cal_ack(struct iwl8265_calibration*,uint64_t epoch,uint32_t ticket,int accepted);
/* Accept only a verified unsolicited payload from this INIT queue.
 * 1 accepted, 0 unrelated/stale, -1 failed and discarded. */
int iwl8265_cal_note(struct iwl8265_calibration*,uint64_t epoch,unsigned opcode,const void*,size_t);
/* No reuse across a different adapter/boot; even the same adapter must
 * present a new firmware queue after independently verified quiescence. */
int iwl8265_cal_runtime(struct iwl8265_calibration*,const struct iwl8265_pager*,
 uint64_t adapter,uint64_t epoch,unsigned flags);
void iwl8265_cal_discard(struct iwl8265_calibration*);
/* Authorize the scan codec through actual completed replay state in
 * this model. The caller must still validate live runtime/scan config,
 * RF and owner intent and verify the two channel policies. */
int iwl8265_cal_scan(const struct iwl8265_calibration*,uint64_t adapter,uint64_t epoch,
 const struct iwl8265_fw_profile*,const struct iwl8265_scan_board*,unsigned flags,
 uint64_t firmware_rx20,uint64_t platform_rx20,uint32_t uid,unsigned mac_id,
 struct iwl8265_scan_request*);
#endif
