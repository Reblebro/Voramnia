#ifndef VORAMNIA_IWL8265_SCAN_RX_H
#define VORAMNIA_IWL8265_SCAN_RX_H
#include "iwl8265_scan.h"
#include "iwl8265_rx.h"

struct iwl8265_scan_rx {uint64_t epoch;uint32_t uid;unsigned channel,fresh;};
/* Decoder for synchronized, newly completed legacy 8265 receive pages.
 * It exposes beacon data only to the local survey. It does not run a
 * scan, accept management commands or take ownership of DMA memory. */
int iwl8265_scan_rx_begin(struct iwl8265_scan_rx*,uint64_t,const struct iwl8265_scan_survey*);
/* Accept one already-bounded packet (including its 4-byte FW header). */
int iwl8265_scan_rx_frame(struct iwl8265_scan_rx*,uint64_t,struct iwl8265_scan_survey*,const void*,size_t);
int iwl8265_scan_rx_page(struct iwl8265_scan_rx*,uint64_t,struct iwl8265_scan_survey*,const void*,size_t);
#endif
