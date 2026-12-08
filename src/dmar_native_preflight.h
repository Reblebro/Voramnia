#ifndef VORAMNIA_DMAR_NATIVE_PREFLIGHT_H
#define VORAMNIA_DMAR_NATIVE_PREFLIGHT_H
#include "uefi.h"
#include "iwl8265_native.h"
#include "dmar_guard.h"
/* Caller owns this object for the whole transaction. Do not retain EFI pointers. */
struct dmar_native_probe {const struct vm*vm;const struct dmar_guard*guard;};
enum dmar_identity dmar_native_prepare(const struct boot_info*,struct vm*,int,
                                      struct dmar_native_probe*);
int dmar_native_read(void*,uint64_t,unsigned,uint32_t*);
struct dmar_preflight_report {
 enum iwl_native_result pci;
 enum dmar_identity dma;
 unsigned units,bar;
};
void dmar_native_preflight(const struct boot_info*,struct vm*,const struct pci_inventory*,
                           pci_read,int,int,struct dmar_preflight_report*);
enum { DMAR_REPORT_LEN=35 };
void dmar_preflight_text(const struct dmar_preflight_report*,char[DMAR_REPORT_LEN]);
void draw_dmar_preflight(const struct boot_info*,const struct dmar_preflight_report*);
#endif
