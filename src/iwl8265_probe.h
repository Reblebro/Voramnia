#ifndef VORAMNIA_IWL8265_PROBE_H
#define VORAMNIA_IWL8265_PROBE_H
#include <stdint.h>
#include <stddef.h>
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
/* Whitelist-only owner report. Values are counts and flags: never device
 * paths, handles, register dumps, MAC addresses, names, or user data. */
struct iwl8265_report {
 unsigned matches,owners_known,drivers,children,exclusive,pci_flags,services;
};
enum { IWL_REPORT_WIFI=1,IWL_REPORT_WIFI2=2,IWL_REPORT_SNP=4,
       IWL_REPORT_CFG_KNOWN=1,IWL_REPORT_MEM=2,IWL_REPORT_MASTER=4,
       IWL_REPORT_TEXT_CAP=76 };
size_t iwl8265_report_text(char*,size_t,enum iwl8265_clock_result,const struct iwl8265_report*);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "uefi.h"
struct iwl_efi_open_info {handle agent,controller;uint32_t attributes,count;};
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*);
enum iwl8265_clock_result efi_iwl8265_inspect(struct system_table*);
void efi_iwl8265_report(struct system_table*,struct iwl8265_report*);
enum iwl8265_clock_result efi_iwl8265_clock_test(handle,struct system_table*);
#ifdef VORAMNIA_TEST_IWL8265_HANDOFF
/* Experimental only. Never linked into the owner EFI desktop. A plan contains
 * local handles and must not be written to a report, disk, or network. */
struct iwl8265_stop_plan {handle device,driver;void*pci;};
struct iwl_efi_driver_binding {
 status (*supported)(struct iwl_efi_driver_binding*,handle,void*);
 status (*start)(struct iwl_efi_driver_binding*,handle,void*);
 status (*stop)(struct iwl_efi_driver_binding*,handle,size_t,handle*);
 uint32_t version;
 handle image,binding;
};
enum iwl8265_stop_result {
 IWL_STOP_DECLINED=0,IWL_STOP_RELEASED,IWL_STOP_RESTART_REQUIRED
};
int efi_iwl8265_stop_plan(handle,struct system_table*,struct iwl8265_stop_plan*);
enum iwl8265_stop_result efi_iwl8265_stop_confirm(
 handle,struct system_table*,struct iwl8265_stop_plan*,int);
enum iwl8265_clock_result efi_iwl8265_boot_clock_once(
 handle,struct system_table*,enum iwl8265_stop_result*);
#endif
#endif
#endif
