#ifndef VORAMNIA_IWL8265_RX_H
#define VORAMNIA_IWL8265_RX_H
#include "iwl8265_upload.h"
enum { IWL_RX_PAGE=4096, IWL_RX_SLOTS=256, IWL_RX_POST=248, IWL_RX_STATUS=1024,
       IWL_RX_BYTES=(IWL_RX_SLOTS+1)*IWL_RX_PAGE };
struct iwl8265_rx_layout {
 uint32_t descriptor_reg,status_reg;
 unsigned posted,next;
};
/* Prepare only previously unmapped or confirmed quiescent coherent memory.
 * bus is the device address returned by the DMA mapper, not a host pointer. */
int iwl8265_rx_prepare(void*,size_t,uint64_t,struct iwl8265_rx_layout*);
int iwl8265_rx_verify(const void*,size_t,uint64_t,const struct iwl8265_rx_layout*);
/* Consume an already synchronized snapshot of completed RX buffers. This is
 * a one-shot boot queue: no wrap or buffer reuse before hardware quiesces.
 * Returns -1 on invalid queue state, 0 for no ALIVE, 1 for a decoded ALIVE. */
int iwl8265_rx_completed(struct iwl8265_rx_layout*,const void*,size_t,enum iwl8265_alive_state*);
#endif
