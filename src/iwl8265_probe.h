#ifndef VORAMNIA_IWL8265_PROBE_H
#define VORAMNIA_IWL8265_PROBE_H
#include <stdint.h>
/* Automatic probe does not change PCI or device state. */
enum iwl8265_probe_state { IWL_NOT_FOUND=0, IWL_FOUND=1, IWL_REGISTERS_READ=2 };
enum { IWL8265_PCI_ID=0x24fd8086, IWL8265_PCI_NETWORK_OTHER=0x028000,
       IWL8265_CSR_REV=0x028, IWL8265_CSR_GP=0x024 };
typedef int (*iwl8265_read)(void*,uint32_t,uint32_t*);
typedef int (*iwl8265_write)(void*,uint32_t,uint32_t);
typedef int (*iwl8265_wait)(void*,unsigned);
int iwl8265_registers(uint16_t,iwl8265_read,void*,uint32_t*,uint32_t*);
enum iwl8265_clock_result {
 IWL_CLOCK_NOT_RUN=0, IWL_CLOCK_READY, IWL_CLOCK_TIMEOUT, IWL_CLOCK_NOT_FOUND,
 IWL_CLOCK_MULTIPLE, IWL_CLOCK_NO_BAR, IWL_CLOCK_NO_MMIO, IWL_CLOCK_CLEANUP,
 IWL_CLOCK_UNAVAILABLE, IWL_CLOCK_DRIVER_BOUND, IWL_CLOCK_MASTER_ENABLED,
 IWL_CLOCK_MAC_BUSY, IWL_CLOCK_CLAIM_FAILED, IWL_CLOCK_WLAN_BOUND,
 IWL_CLOCK_OWNER_UNKNOWN
};
/* Ask the legacy NIC to start its clock; restore only the bit we own.
 * Caller must establish register access and exclude any existing driver or DMA. */
enum iwl8265_clock_result iwl8265_clock_try(iwl8265_read,iwl8265_write,iwl8265_wait,void*);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "uefi.h"
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*);
enum iwl8265_clock_result efi_iwl8265_inspect(struct system_table*);
enum iwl8265_clock_result efi_iwl8265_clock_test(handle,struct system_table*);
#endif
#endif
