#ifndef VORAMNIA_UEFI_PCI_DMA_H
#define VORAMNIA_UEFI_PCI_DMA_H
#include "uefi_pci_io.h"
enum { EFI_DMA_PAGE=4096, EFI_DMA_MAX_PAGES=512 };
struct efi_dma_window {
 struct pci_io*pci;
 void*host,*cookie;uint64_t bus;size_t pages;
 unsigned mapped,ready,hardware_live;
};
/* The caller must supply zero-initialized state on the first call and hold
 * the PCI device lease. Does not turn on bus mastering or touch any device
 * register. Even on failure, a retained host/mapping can require cleanup. */
int efi_dma_prepare(struct efi_dma_window*,struct pci_io*,size_t pages);
/* The transport calls mark_live before publishing the address to the card.
 * Do not clear this state based on a time limit alone. */
int efi_dma_mark_live(struct efi_dma_window*);
/* Hardware quiescence is a transport obligation: stop DMA, verify idle, and
 * clear bus mastering before releasing. Failure leaves pages quarantined. */
int efi_dma_release(struct efi_dma_window*,int proven_quiescent);
#endif
