#ifndef VORAMNIA_IWL8265_BOOT_CORE_H
#define VORAMNIA_IWL8265_BOOT_CORE_H
#include "iwl8265_rx.h"
#include "iwl8265_wait.h"
enum iwl8265_boot_result {
 IWL_BOOT_REJECTED=0,IWL_BOOT_NOT_OWNED,IWL_BOOT_NO_DMA,IWL_BOOT_START_FAILED,
 IWL_BOOT_TRANSFER_FAILED,IWL_BOOT_ALIVE_TIMEOUT,IWL_BOOT_BAD_RX,
 IWL_BOOT_FIRMWARE_ERROR,IWL_BOOT_RX_RADIO_BLOCKED,IWL_BOOT_ALIVE,IWL_BOOT_QUARANTINED,
 IWL_BOOT_BOARD_READY,IWL_BOOT_COMMAND_FAILED,IWL_BOOT_COMMAND_TIMEOUT,IWL_BOOT_BAD_BOARD,
 IWL_BOOT_CALIBRATED,IWL_BOOT_CAL_FAILED,IWL_BOOT_CAL_TIMEOUT,
 IWL_BOOT_RT_REPLAYED,IWL_BOOT_RT_TIMEOUT,IWL_BOOT_RT_NO_ALIVE,IWL_BOOT_RT_FAILED,
 IWL_BOOT_SURVEY_READY,IWL_BOOT_SURVEY_FAILED,IWL_BOOT_SURVEY_TIMEOUT,
#ifdef VORAMNIA_8265_JOIN_LAB
 IWL_BOOT_CREDENTIALS_CANCELED,IWL_BOOT_CREDENTIALS_UNAVAILABLE,
 IWL_BOOT_JOIN_NO_NETWORK,IWL_BOOT_JOIN_NOT_WPA2,IWL_BOOT_JOIN_GAP,
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 IWL_BOOT_JOIN_ACTIVE_DONE,IWL_BOOT_JOIN_ACTIVE_FAILED,
 IWL_BOOT_JOIN_ACTIVE_TIMEOUT,IWL_BOOT_JOIN_ACTIVE_REJECTED
#endif
#endif
};
struct iwl8265_boot_ops {
 void*ctx;
 int (*preflight)(void*);
 int (*start_rx)(void*,const struct iwl8265_rx_layout*);
 /* Return the exact ticket only for the observed hardware completion. */
 int (*transfer)(void*,const struct iwl8265_chunk*,const struct iwl8265_fh_write*,uint32_t*);
 int (*section)(void*,unsigned cpu,unsigned completed);
 int (*cpu_done)(void*,unsigned cpu);
 int (*sync_rx)(void*,unsigned microseconds);
 /* Success means DMA off, engines idle, and interrupts deasserted. */
 int (*stop)(void*);
 struct iwl_wait_ops wait;
};
struct iwl_boot_window {void*host;uint64_t bus;size_t bytes;};
struct iwl_boot_buffers {struct iwl_boot_window rx,stage;};
struct iwl_boot_memory {
 void*ctx;
 /* Reserve two disjoint, coherent windows. On partial failure, the
    release callback is still responsible for any reservation it owns. */
 int (*prepare)(void*,struct iwl_boot_buffers*);
 int (*expose)(void*);  /* Last safety gate before any hardware callback. */
 int (*release)(void*,int quiescent);
};
enum iwl8265_boot_result iwl8265_boot_run(const struct iwl_boot_memory*,
                                         const struct iwl8265_boot_ops*,const void*,size_t);
#endif
