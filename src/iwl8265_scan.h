#ifndef VORAMNIA_IWL8265_SCAN_H
#define VORAMNIA_IWL8265_SCAN_H
#include "iwl8265_nvm.h"

enum {
 IWL_SCAN_BOARD_CHANNELS=51, IWL_SCAN_FW_SLOTS=52,
 IWL_SCAN_V7_FIXED=48, IWL_SCAN_SLOT_BYTES=8, IWL_SCAN_V1_TAIL=1220,
 IWL_SCAN_V7_BYTES=IWL_SCAN_V7_FIXED+IWL_SCAN_FW_SLOTS*IWL_SCAN_SLOT_BYTES+IWL_SCAN_V1_TAIL
};
#define IWL_SCAN_CHANNEL_MASK ((1ull<<IWL_SCAN_BOARD_CHANNELS)-1)
struct iwl8265_scan_board {uint64_t rx20;uint32_t nvm_version;unsigned bands,lar,tx_ant,rx_ant;};
/* Results are short-lived hardware capability data; no MAC or raw NVM. */
int iwl8265_scan_board_read(const struct iwl_nvm_reader*,struct iwl8265_scan_board*);
/* Exact v3 firmware MCC response payload after the verified transaction
 * header is stripped. Does not send or set a country/country override. */
int iwl8265_scan_mcc_read(const void*,size_t,uint64_t*);
enum {
 IWL_SCAN_RUNTIME=1, IWL_SCAN_CALIBRATED=2, IWL_SCAN_CONFIGURED=4,
 IWL_SCAN_RADIO_ALLOWED=8, IWL_SCAN_OWNER_REQUESTED=16, IWL_SCAN_READY=31
};
struct iwl8265_scan_request {
 uint8_t bytes[IWL_SCAN_V7_BYTES];
 uint64_t channels;
 uint32_t uid;
 unsigned count;
};
/* Host codec only. All readiness bits and runtime regulatory maps must
 * come from the trusted live owner in the same epoch, not remote input.
 * Produces only a one-shot passive payload. No probes, firmware call or MMIO. */
int iwl8265_scan_build(const struct iwl8265_fw_profile*,const struct iwl8265_scan_board*,
 unsigned ready,uint64_t firmware_rx20,uint64_t platform_rx20,uint32_t uid,unsigned mac_id,
 struct iwl8265_scan_request*);
/* 802.11 beacon payload from a verified good-FCS RX buffer, excluding FCS.
 * Contents are untrusted bytes for a local network picker. Never publish. */
struct iwl8265_scan_beacon {uint8_t bssid[6],ssid[32],ssid_len,channel,privacy;
#ifdef VORAMNIA_8265_JOIN_LAB
 uint8_t wpa2; /* Valid RSN IE: WPA2-PSK, CCMP group and pairwise. */
#endif
};
int iwl8265_scan_read_beacon(const struct iwl8265_scan_request*,unsigned rx_channel,
 const void*,size_t,struct iwl8265_scan_beacon*);
enum { IWL_SCAN_NETWORK_LIMIT=32 };
enum iwl8265_scan_phase { IWL_SCAN_IDLE, IWL_SCAN_PENDING, IWL_SCAN_DONE, IWL_SCAN_DISCARDED };
struct iwl8265_scan_survey {
 uint64_t channels;
 uint32_t uid;
 unsigned count;
 enum iwl8265_scan_phase phase;
 struct iwl8265_scan_beacon entries[IWL_SCAN_NETWORK_LIMIT];
};
/* Begin only after the trusted command owner observes acceptance. Keep
 * buffered network names private, and use a fresh survey each epoch. */
int iwl8265_scan_survey_start(struct iwl8265_scan_survey*,const struct iwl8265_scan_request*);
int iwl8265_scan_survey_beacon(struct iwl8265_scan_survey*,unsigned,const void*,size_t);
/* Completion v1 payload: 1 success, 0 stale/other, -1 discarded. */
int iwl8265_scan_survey_complete(struct iwl8265_scan_survey*,const void*,size_t);
void iwl8265_scan_survey_discard(struct iwl8265_scan_survey*);
#ifdef VORAMNIA_8265_JOIN_LAB
struct iwl8265_scan_target {uint8_t bssid[6],channel;};
enum iwl8265_scan_match { IWL_SCAN_MATCH_NONE, IWL_SCAN_MATCH_NOT_WPA2, IWL_SCAN_MATCH_WPA2 };
/* Constant-time local credential match against a completed survey. */
int iwl8265_scan_select(const struct iwl8265_scan_survey*,const uint8_t*,size_t,
 struct iwl8265_scan_target*,enum iwl8265_scan_match*);
#endif
#endif
