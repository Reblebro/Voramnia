#ifndef VORAMNIA_IWL8265_LEGACY_RX_H
#define VORAMNIA_IWL8265_LEGACY_RX_H
#include "iwl8265_rx.h"
struct iwl8265_rx_io {
 void*ctx;size_t bar_bytes;
 int (*read)(void*,uint32_t,uint32_t*);
 int (*write)(void*,uint32_t,uint32_t);
 int (*wait_us)(void*,unsigned);
 int (*publish_buffers)(void*);
};
/* Caller must separately hold NIC access and verify an owning DMA context.
 * A failed start can be partial; always run the guarded shutdown path. */
int iwl8265_legacy_rx_prime(const struct iwl8265_rx_io*,const struct iwl8265_rx_layout*);
int iwl8265_legacy_rx_activate(const struct iwl8265_rx_io*,const struct iwl8265_rx_layout*,int (*)(void*));
int iwl8265_legacy_rx_start(const struct iwl8265_rx_io*,const struct iwl8265_rx_layout*);
/* Only verifies RX channel 0. This does not prove that service-channel
 * DMA, TX, PCI bus mastering or the firmware processors have stopped. */
int iwl8265_legacy_rx_stop(const struct iwl8265_rx_io*);
#endif
