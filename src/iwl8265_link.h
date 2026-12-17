#ifndef VORAMNIA_IWL8265_LINK_H
#define VORAMNIA_IWL8265_LINK_H
#include "iwl8265_fh_transport.h"

enum iwl8265_link_stage {
 IWL_LINK_NONE, IWL_LINK_PCI, IWL_LINK_CSR, IWL_LINK_OWNER, IWL_LINK_RESET,
 IWL_LINK_CLOCK, IWL_LINK_ASLEEP, IWL_LINK_RF_BLOCKED, IWL_LINK_QUEUES,
 IWL_LINK_DMA_POLICY, IWL_LINK_MASTER, IWL_LINK_RX, IWL_LINK_UPLOAD,
 IWL_LINK_WAIT_REPLY, IWL_LINK_SKU, IWL_LINK_MAILBOX, IWL_LINK_WARM, IWL_LINK_RELEASE_CPU, IWL_LINK_RX_POINTERS, IWL_LINK_ROUTE, IWL_LINK_PROFILE, IWL_LINK_SCHEDULER,
 IWL_LINK_COMMAND, IWL_LINK_CALIBRATION, IWL_LINK_RUNTIME, IWL_LINK_SURVEY,
#ifdef VORAMNIA_8265_JOIN_LAB
 IWL_LINK_CREDENTIALS, IWL_LINK_JOIN_MATCH, IWL_LINK_JOIN_GAP,
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 IWL_LINK_JOIN_ACTIVE
#endif
#endif
};
struct iwl8265_link_io {
 struct iwl8265_rx_io rx;
 /* Command accesses must revalidate the exact 8265 and reject altered
    capabilities before writing. change must never use a 32-bit store. */
 int (*command)(void*,uint16_t*);
 int (*change)(void*,uint16_t,uint16_t);
 int (*dma_allowed)(void*); /* Repeat live remapper policy before setting BME. */
 int (*contain)(void*,uint16_t,uint16_t); /* If ours, stop bus mastering even with uncertain PM/IRQ. */
};
struct iwl8265_link {
 const struct iwl8265_link_io*io;
 uint16_t old,pio,dma;
 uint32_t gp,iface,sku_before;
 uint32_t kw_previous,kw_ours;
 unsigned sku_changed,kw_written;
 unsigned modified,attempted,armed,held,settled,stopped;
 enum iwl8265_link_stage stage;
};
int iwl8265_link_prepare(struct iwl8265_link*,const struct iwl8265_link_io*,uint32_t phy_sku);
int iwl8265_link_arm(struct iwl8265_link*,uint64_t warm_bus);
int iwl8265_link_enter(struct iwl8265_link*);
int iwl8265_link_leave(struct iwl8265_link*);
int iwl8265_link_prph_read(struct iwl8265_link*,uint32_t,uint32_t*);
int iwl8265_link_prph_write(struct iwl8265_link*,uint32_t,uint32_t);
int iwl8265_link_bus_off(struct iwl8265_link*);
int iwl8265_link_release(struct iwl8265_link*);
/* Emergency: attempt only the exact BME clear, never a BAR access, reset,
 * interrupt clear or pointer restore. Does not prove the device stopped. */
int iwl8265_link_emergency(struct iwl8265_link*);
int iwl8265_init_register(uint32_t,int);
#endif
