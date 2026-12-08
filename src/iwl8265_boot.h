#ifndef VORAMNIA_IWL8265_BOOT_H
#define VORAMNIA_IWL8265_BOOT_H
#include "iwl8265_boot_core.h"
#include "uefi_pci_dma.h"
struct iwl8265_boot_session { struct efi_dma_window rx,stage; };
enum iwl8265_boot_result iwl8265_boot_once(struct iwl8265_boot_session*,struct pci_io*,
                                         const struct iwl8265_boot_ops*,const void*,size_t);
#endif
