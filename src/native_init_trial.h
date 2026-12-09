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
};
enum { INIT_REPORT_LEN=79 };
void native_init_run(const struct boot_info*,struct pci_inventory*,struct vm*,struct physmem*,
                     int,int,struct native_init_report*);
void native_init_text(const struct native_init_report*,char[INIT_REPORT_LEN]);
void draw_native_init(const struct boot_info*,const struct native_init_report*);
#endif
