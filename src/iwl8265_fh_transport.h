#ifndef VORAMNIA_IWL8265_FH_TRANSPORT_H
#define VORAMNIA_IWL8265_FH_TRANSPORT_H
#include "iwl8265_legacy_rx.h"
struct iwl8265_fh_io {
 struct iwl8265_rx_io rx;
 /* Access is already scoped to this one Intel device and its mapped BAR. */
 int (*nic_enter)(void*);
 int (*nic_leave)(void*);
 int (*prph_read)(void*,uint32_t,uint32_t*);
 int (*prph_write)(void*,uint32_t,uint32_t);
 int (*bus_master_clear)(void*);  /* Clear and verify PCI command on this function. */
 int (*release_link)(void*);      /* Restore clock/memory state after stop. */
};
struct iwl8265_fh {
 const struct iwl8265_fh_io*io;
 uint64_t staging_bus;
 uint32_t saved_bank;
 unsigned ticket,cpu,sections,failed,booting,closed,bank_changed;
};
int iwl8265_fh_start(struct iwl8265_fh*,const struct iwl8265_rx_layout*);
int iwl8265_fh_transfer(struct iwl8265_fh*,const struct iwl8265_chunk*,
                        const struct iwl8265_fh_write*,uint32_t*);
int iwl8265_fh_section(struct iwl8265_fh*,unsigned,unsigned);
int iwl8265_fh_cpu_done(struct iwl8265_fh*,unsigned);
int iwl8265_fh_stop(struct iwl8265_fh*);
#endif
