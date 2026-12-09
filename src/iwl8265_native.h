#ifndef VORAMNIA_IWL8265_NATIVE_H
#define VORAMNIA_IWL8265_NATIVE_H
#include <stddef.h>
#include <stdint.h>
#include "pci.h"
#include "vm.h"

/* Plain values only: no borrowed EFI pointers/handles survive boot services. */
struct iwl_native_seed {
 uint64_t base,length;
 uint32_t class_revision,bar_low,bar_high;
 uint16_t command;
 uint8_t found,bus,slot,function;
};
enum iwl_native_result {
 IWL_NATIVE_MISSING=1,IWL_NATIVE_AMBIGUOUS,IWL_NATIVE_NO_SEED,
 IWL_NATIVE_ID_CHANGED,IWL_NATIVE_BAR_CHANGED,IWL_NATIVE_ACTIVE,
 IWL_NATIVE_CAPS_UNKNOWN,IWL_NATIVE_POWERED_DOWN,IWL_NATIVE_BAD_MAPPING,
 IWL_NATIVE_WINDOW_READY,IWL_NATIVE_CONFIG_UNAVAILABLE
};
int iwl_native_bar(struct iwl_native_seed*,const uint8_t*,size_t);
enum iwl_native_result iwl_native_validate(const struct iwl_native_seed*,const struct pci_inventory*,
                                          pci_read,void*);
int iwl_native_same_function(const struct iwl_native_seed*,pci_read,void*);
int iwl_native_command_state(const struct iwl_native_seed*,pci_read,void*,uint16_t*);
/* Read-only endpoint PCI + PCIe error latches. Never clear W1C state. */
struct iwl_native_pci_errors { uint16_t legacy; uint8_t pcie; };
int iwl_native_pci_snapshot(const struct iwl_native_seed*,pci_read,void*,struct iwl_native_pci_errors*);
unsigned iwl_native_pci_delta(const struct iwl_native_pci_errors*,const struct iwl_native_pci_errors*);
int iwl_native_map_clock_page(const struct iwl_native_seed*,struct vm*,const void*,size_t,size_t);
int iwl_native_map_flow_pages(const struct iwl_native_seed*,struct vm*,const void*,size_t,size_t);
#ifdef VORAMNIA_NATIVE_8265_LAB
struct system_table;
void efi_iwl_native_seed(struct system_table*,struct iwl_native_seed*);
#endif
#endif
