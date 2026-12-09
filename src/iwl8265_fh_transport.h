#ifndef VORAMNIA_IWL8265_FH_TRANSPORT_H
#define VORAMNIA_IWL8265_FH_TRANSPORT_H
#include "iwl8265_legacy_rx.h"
#include "iwl8265_wait.h"
struct iwl8265_fh_io {
 struct iwl8265_rx_io rx;
 /* Access is already scoped to this one Intel device and its mapped BAR. */
 int (*nic_enter)(void*);
 int (*nic_leave)(void*);
 int (*prph_read)(void*,uint32_t,uint32_t*);
 int (*prph_write)(void*,uint32_t,uint32_t);
 int (*bus_master_clear)(void*);  /* Clear and verify PCI command on this function. */
 int (*release_link)(void*);      /* Restore clock/memory state after stop. */
 struct iwl_wait_ops wait;
};
enum iwl8265_fh_phase {
 IWL_FH_NONE, IWL_FH_PLAN, IWL_FH_LEASE, IWL_FH_OTHER_TX, IWL_FH_STALE,
 IWL_FH_BANK, IWL_FH_BUFFER, IWL_FH_DESCRIPTOR, IWL_FH_LEAVE, IWL_FH_FATAL,
 IWL_FH_NO_COMPLETION, IWL_FH_CLOCK, IWL_FH_ACK_LEASE, IWL_FH_ACK_CLEAR,
 IWL_FH_BANK_RESTORE, IWL_FH_ACK_LEAVE, IWL_FH_COMPLETE, IWL_FH_SECTION
};
/* Legacy scheduler FIFO enable register, internal PRPH address. */
#define IWL8265_SCD_TXFACT 0xa02c10u
enum { IWL_FH_DOORBELL=1, IWL_FH_CSR_SEEN=2, IWL_FH_RAW_SEEN=4, IWL_FH_ERROR_SEEN=8 };
struct iwl8265_fh {
 const struct iwl8265_fh_io*io;
 uint64_t staging_bus;
 unsigned firmware_phase; /* INIT unless explicitly assigned to a new runtime owner. */
 uint32_t saved_bank;
 unsigned ticket,cpu,sections,failed,booting,closed,bank_changed,rx_primed,rx_ready;
 enum iwl8265_fh_phase phase;
 unsigned observations;
 /* Offline fault classes only; no bus addresses or arbitrary register dump. */
 unsigned faults;
};
int iwl8265_fh_prime_receive(struct iwl8265_fh*,const struct iwl8265_rx_layout*);
int iwl8265_fh_activate_receive(struct iwl8265_fh*,const struct iwl8265_rx_layout*,int (*)(void*));
int iwl8265_fh_start_receive(struct iwl8265_fh*,const struct iwl8265_rx_layout*);
int iwl8265_fh_release_cpu(struct iwl8265_fh*);
int iwl8265_fh_start(struct iwl8265_fh*,const struct iwl8265_rx_layout*);
int iwl8265_fh_transfer(struct iwl8265_fh*,const struct iwl8265_chunk*,
                        const struct iwl8265_fh_write*,uint32_t*);
int iwl8265_fh_section(struct iwl8265_fh*,unsigned,unsigned);
int iwl8265_fh_cpu_done(struct iwl8265_fh*,unsigned);
int iwl8265_fh_stop(struct iwl8265_fh*);
#endif
