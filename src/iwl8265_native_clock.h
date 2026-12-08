#ifndef VORAMNIA_IWL8265_NATIVE_CLOCK_H
#define VORAMNIA_IWL8265_NATIVE_CLOCK_H
#include "iwl8265_native.h"
#include "iwl8265_probe.h"

/* The future kernel backend must write only the 16-bit Command at offset 4,
 * never the adjacent W1C Status. CSR callbacks use physical, UC-mapped addresses.
 * This transaction is exercised off-device and is not in any shipped EFI. */
struct iwl_native_clock_ops {
 pci_read cfg;
 int (*command)(void*,uint8_t,uint8_t,uint8_t,uint16_t);
 int (*csr_read)(void*,uint64_t,uint32_t*);
 int (*csr_write)(void*,uint64_t,uint32_t);
 iwl8265_wait pause_us;
};
enum iwl8265_clock_result iwl_native_clock_once(
 const struct iwl_native_seed*,const struct pci_inventory*,struct vm*,const void*,size_t,size_t,
 const struct iwl_native_clock_ops*,void*);
#endif
