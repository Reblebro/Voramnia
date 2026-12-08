#ifndef VORAMNIA_IWL8265_PROBE_H
#define VORAMNIA_IWL8265_PROBE_H
#include <stdint.h>
/* Capability probe only: no reset, power change, DMA, NIC firmware, or RF. */
enum iwl8265_probe_state { IWL_NOT_FOUND=0, IWL_FOUND=1, IWL_REGISTERS_READ=2 };
enum { IWL8265_PCI_ID=0x24fd8086, IWL8265_PCI_NETWORK_OTHER=0x028000,
       IWL8265_CSR_REV=0x028, IWL8265_CSR_GP=0x024 };
typedef int (*iwl8265_read)(void*,uint32_t,uint32_t*);
int iwl8265_registers(uint16_t,iwl8265_read,void*,uint32_t*,uint32_t*);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "uefi.h"
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*);
#endif
#endif
