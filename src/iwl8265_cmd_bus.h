#ifndef VORAMNIA_IWL8265_CMD_BUS_H
#define VORAMNIA_IWL8265_CMD_BUS_H
#include "iwl8265_cmd_hw.h"

/* The native owner supplies checked 32-bit BAR access and a live route
 * predicate. They must be tied to the exact PCI function, clock lease,
 * and mapped command/RX/byte-count DMA windows before this is bound. */
struct iwl8265_cmd_bar {
 void*ctx;
 int (*guard)(void*,uint64_t);
 int (*hold)(void*,uint64_t);
 int (*release)(void*);
 int (*read32)(void*,uint32_t,uint32_t*);
 int (*write32)(void*,uint32_t,uint32_t);
 int (*sync)(void*,enum iwl_cmd_sync);
 int (*delay)(void*,unsigned);
 int (*contain)(void*,uint64_t);
};
struct iwl8265_cmd_bus {
 const struct iwl8265_cmd_bar*bar;
 struct iwl8265_cmd_hw_io io;
 uint64_t epoch;
 uint32_t sram;
 unsigned held,ended;
};
/* Independently read SCD before binding the indirect adapter. Exactly one
 * selector is permitted here. 0: unavailable, lease released; -1: owner
 * may have been lost, caller must contain and quarantine. */
int iwl8265_cmd_bar_read_scheduler(const struct iwl8265_cmd_bar*,uint64_t,uint32_t*);
/* Narrow adapter for the INIT command scheduler, not a general MMIO
 * interface. sram must already be verified both from INIT ALIVE and
 * against the platform's device SRAM range. No hardware I/O at bind. */
int iwl8265_cmd_bus_bind(struct iwl8265_cmd_bus*,const struct iwl8265_cmd_bar*,
 uint64_t epoch,uint32_t sram,uint32_t sram_lo,uint32_t sram_end);
#endif
