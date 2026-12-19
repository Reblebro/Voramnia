#ifndef VORAMNIA_NATIVE_INIT_TRIAL_H
#define VORAMNIA_NATIVE_INIT_TRIAL_H
#include "iwl8265_native_platform.h"
#include "iwl8265_link.h"
#include "native_wifi_timer.h"
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
#include "iwl8265_route.h"
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
#include "iwl8265_survey_transport.h"
#endif
#ifdef VORAMNIA_8265_JOIN_LAB
#include "wifi_credentials.h"
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "wifi_update.h"
#endif
struct native_init_report {
 enum iwl_native_result pci;
 enum dmar_identity dma;
 enum wifi_time_kind timer;
 enum iwl8265_link_stage stage;
 enum iwl8265_boot_result result;
 unsigned chunks, ran, observations, faults, pci_faults, phase_aer[4], emergency, route;
 enum iwl8265_fh_phase transfer;
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 enum iwl8265_route_detail route_detail;
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
 struct iwl_survey_view networks;
#endif
#ifdef VORAMNIA_8265_JOIN_LAB
 uint8_t join_matched,join_channel,join_bssid[6];
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 uint8_t join_stage,join_error;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 uint8_t update_status,update_stage;
#endif
#endif
#endif
};
enum { INIT_REPORT_LEN=79 };
void native_init_run(const struct boot_info*,struct pci_inventory*,struct vm*,struct physmem*,
                     int,int,struct native_init_report*);
void native_init_text(const struct native_init_report*,char[INIT_REPORT_LEN]);
int native_init_quarantined(const struct native_init_report*);
#ifdef VORAMNIA_8265_JOIN_LAB
/* Lab 40 takes credentials only from local private input. */
void native_init_join_run(const struct boot_info*,struct pci_inventory*,struct vm*,struct physmem*,
                          int,int,const struct wifi_credentials*,struct native_init_report*);
#ifdef VORAMNIA_8265_COMMAND_LAB
enum iwl8265_boot_result native_init_command_result(enum iwl_init_session_result);
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
enum iwl8265_boot_result native_init_runtime_result(enum iwl_runtime_result);
#endif
void native_init_join_credentials_failed(struct native_init_report*,int unavailable);
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
void native_init_join_update_run(const struct boot_info*,struct pci_inventory*,struct vm*,struct physmem*,
                          int,int,const struct wifi_credentials*,const struct wifi_update_request*,
                          struct native_init_report*);
const char* native_init_update_detail(const struct native_init_report*);
const char* native_init_update_note(const struct native_init_report*);
#endif
#endif
#ifdef VORAMNIA_8265_CONTINUE_LAB
 /* Lab 39 reports the exact post-ALIVE stage while preserving older reports. */
enum iwl8265_link_stage native_init_stage_for_result(enum iwl8265_boot_result,enum iwl8265_link_stage);
const char* native_init_screen_detail(const struct native_init_report*);
const char* native_init_screen_label(const struct native_init_report*);
#endif
void draw_native_init(const struct boot_info*,const struct native_init_report*);
#endif
