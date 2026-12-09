#ifndef VORAMNIA_ACPI_H
#define VORAMNIA_ACPI_H
#include <stdint.h>
#include <stddef.h>
#define MAX_IOAPIC 16
#ifdef VORAMNIA_NATIVE_8265_TRIAL
#include "native_wifi_time.h"
#endif
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
#include "dmar_guard.h"
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
#include "pcie_ecam.h"
#endif
struct acpi_info {unsigned rsdp_valid,fadt_valid,has_8042,legacy_devices,madt_valid,has_pic,ioapic_count;uint64_t ioapic[MAX_IOAPIC];
#ifdef VORAMNIA_NATIVE_8265_TRIAL
 struct wifi_pm wlan_pm;
#endif
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
 struct dmar_guard wlan_dmar;
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
 struct pcie_mcfg wlan_mcfg;
#endif
};
typedef const unsigned char* (*acpi_resolve)(void*,uint64_t,size_t);
void acpi_probe(struct acpi_info*,uint64_t,acpi_resolve,void*);
#endif
