#ifndef VORAMNIA_NATIVE_PREBOOT_H
#define VORAMNIA_NATIVE_PREBOOT_H
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
#include "uefi.h"
#include "native_init_trial.h"
#include "wifi_credentials.h"
#include "wifi_update.h"
/* Manual pre-ExitBootServices native 8265 join/fetch. Uses the existing DMA
 * guards and temporary kernel page tables, then restores firmware paging and
 * interrupt state (interrupts stay off after a quarantine so the caller can
 * halt without firmware handlers touching retained DMA pages). The stage
 * callback must remain memory-only. */
int native_preboot_update_run(const struct boot_info*,const struct wifi_credentials*,
                              const struct wifi_update_request*,struct native_init_report*);
#endif
#endif
