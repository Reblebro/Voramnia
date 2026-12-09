#ifndef VORAMNIA_IWL8265_NATIVE_PLATFORM_H
#define VORAMNIA_IWL8265_NATIVE_PLATFORM_H
#include "dmar_native_preflight.h"
#include "iwl8265_native_dma.h"
struct iwl8265_native_platform {
 struct dmar_native_probe probe;
 enum dmar_identity policy;
 const struct boot_info*boot; /* kernel-owned boot handoff values and final memory map */
 const struct vm*vm;
};
/* Validate but do not read/write the candidate DMA host buffer. */
void* iwl8265_platform_wb(void*,uint64_t,size_t);
/* Sets up the platform callbacks without enabling memory decode or bus mastering.
 * Use inside the opt-in post-EBS child, before native_boot_once. One call per boot. */
int iwl8265_platform_prepare(struct iwl8265_native_platform*,struct iwl8265_native_dma*,
                            const struct boot_info*,struct vm*,struct physmem*,
                            const struct pci_inventory*,pci_read,void*,int);
#endif
