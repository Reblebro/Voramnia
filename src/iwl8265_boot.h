#ifndef VORAMNIA_IWL8265_BOOT_H
#define VORAMNIA_IWL8265_BOOT_H
#include "iwl8265_rx.h"
#include "uefi_pci_dma.h"
struct iwl8265_boot_session { struct efi_dma_window rx,stage; };
enum iwl8265_boot_result {
 IWL_BOOT_REJECTED=0,IWL_BOOT_NOT_OWNED,IWL_BOOT_NO_DMA,IWL_BOOT_START_FAILED,
 IWL_BOOT_TRANSFER_FAILED,IWL_BOOT_ALIVE_TIMEOUT,IWL_BOOT_BAD_RX,
 IWL_BOOT_FIRMWARE_ERROR,IWL_BOOT_RX_RADIO_BLOCKED,IWL_BOOT_ALIVE,IWL_BOOT_QUARANTINED
};
/* The hardware binding supplies strongly bounded callbacks. The boot
 * workspace must remain allocated if stop fails, and the device must not
 * be handed to another driver until it is known safe. */
struct iwl8265_boot_ops {
 void*ctx;
 /* One dedicated 8265, with lease, clock and quiescent DMA proved. */
 int (*preflight)(void*);
 int (*start_rx)(void*,const struct iwl8265_rx_layout*);
 /* An exact completion acknowledgment for this ticket is required. The
  * binding owns doorbell fences, window selection and interrupt acks. */
 int (*transfer)(void*,const struct iwl8265_chunk*,const struct iwl8265_fh_write*,uint32_t*ack);
 int (*section)(void*,unsigned cpu,unsigned completed);
 int (*cpu_done)(void*,unsigned cpu);
 /* Wait at most microseconds and make completed buffers coherent for CPU. */
 int (*sync_rx)(void*,unsigned microseconds);
 /* Success means DMA off, engines idle, and interrupts deasserted. */
 int (*stop)(void*);
};
enum iwl8265_boot_result iwl8265_boot_once(struct iwl8265_boot_session*,struct pci_io*,
                                         const struct iwl8265_boot_ops*,const void*,size_t);
#endif
