#ifndef VORAMNIA_IWL8265_FW_PROFILE_H
#define VORAMNIA_IWL8265_FW_PROFILE_H
#include <stddef.h>
#include <stdint.h>
struct iwl8265_calibration_trigger {uint32_t flow,event;};
struct iwl8265_fw_profile {
 uint32_t phy_sku,flags,paging_bytes,scan_channels;
 unsigned command_queue,nvm_version,dqa,lar,umac_scan;
 struct iwl8265_calibration_trigger init_cal,runtime_cal;
 unsigned phy_cfg_abi,tx_ant_abi,paging_abi;
 unsigned scan_abi,scan_config_abi,adaptive_dwell,adaptive_dwell_v2,scan_ext_tail;
 unsigned lar_v3,mcc_current;
};
/* Only the authenticated 8265 API-36 image is accepted here. None of
 * these capabilities grants transmit permission or configures the card. */
int iwl8265_read_profile(const void*,size_t,struct iwl8265_fw_profile*);
uint32_t iwl8265_interface_value(uint32_t,uint32_t);
#endif
