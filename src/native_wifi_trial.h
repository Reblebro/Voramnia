#ifndef VORAMNIA_NATIVE_WIFI_TRIAL_H
#define VORAMNIA_NATIVE_WIFI_TRIAL_H
#include "iwl8265_native_clock.h"
#include "native_wifi_time.h"
#include "uefi.h"
struct native_wifi_status {
 enum iwl_native_result guard;
 enum iwl8265_clock_result clock;
 enum wifi_time_kind timer;
};
void native_wifi_run(const struct boot_info*,const struct pci_inventory*,struct vm*,
                     int,int,struct native_wifi_status*);
void native_wifi_text(const struct native_wifi_status*,char[31]);
void draw_native_wifi(const struct boot_info*,const struct native_wifi_status*);
#endif
