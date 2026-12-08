#ifndef VORAMNIA_DMAR_NATIVE_PREFLIGHT_H
#define VORAMNIA_DMAR_NATIVE_PREFLIGHT_H
#include "uefi.h"
#include "iwl8265_native.h"
#include "dmar_guard.h"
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
