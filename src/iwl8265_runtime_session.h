#ifndef VORAMNIA_IWL8265_RUNTIME_SESSION_H
#define VORAMNIA_IWL8265_RUNTIME_SESSION_H
#include "iwl8265_init_session.h"
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
#include "iwl8265_join_transport.h"
#endif

/* The same memory lease holds all buffers until the verified hard stop. */
struct iwl8265_runtime_windows {
 struct iwl8265_init_windows cmd;
 struct iwl_pg_dma paging[IWL_PG_WINDOWS];
};
struct iwl8265_runtime_memory {
 void*ctx;
 int (*prepare)(void*,struct iwl8265_runtime_windows*);
 int (*expose)(void*);
 int (*release)(void*,int);
};
enum iwl_runtime_result {
 IWL_RT_REJECTED, IWL_RT_NO_DMA, IWL_RT_START, IWL_RT_UPLOAD, IWL_RT_ALIVE,
 IWL_RT_SETUP, IWL_RT_COMMAND, IWL_RT_DEADLINE, IWL_RT_REPLAYED, IWL_RT_QUARANTINE,
 IWL_RT_SURVEY_READY,IWL_RT_SURVEY_FAILED,IWL_RT_SURVEY_TIMEOUT,
#ifdef VORAMNIA_8265_JOIN_LAB
 IWL_RT_JOIN_NO_NETWORK,IWL_RT_JOIN_NOT_WPA2,IWL_RT_JOIN_GAP,
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 IWL_RT_JOIN_ACTIVE_DONE,IWL_RT_JOIN_ACTIVE_FAILED,
 IWL_RT_JOIN_ACTIVE_TIMEOUT,IWL_RT_JOIN_ACTIVE_REJECTED
#endif
#endif
};
struct iwl8265_runtime_session {
 struct iwl8265_pager pager;
 unsigned consumed;
#ifdef VORAMNIA_8265_SURVEY_LAB
 struct iwl8265_survey_transport transport;
 struct iwl_survey_view view; /* Present only after matched completion and full shutdown. */
#ifdef VORAMNIA_8265_JOIN_LAB
 uint8_t join_bssid[6],join_channel,join_matched;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 struct iwl8265_join_transport join;
 uint8_t join_stage,join_error;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 uint8_t update_status,update_stage;
#endif
#endif
#endif
#endif
};
enum { IWL_RT_SURVEY_US=3000000 };
/* Consume actual sealed INIT state after proven full stop, then load the
 * distinct regular image and replay calibration under a fresh lease.
 * For this lab the device stops on every return; no scan is issued. */
enum iwl_runtime_result iwl8265_runtime_run(struct iwl8265_runtime_session*,
 struct iwl8265_init_session*,const struct iwl8265_runtime_memory*,
 const struct iwl8265_init_ops*,const void*,size_t);
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
/* Map a terminal join error to the report result without losing the stage. */
enum iwl_runtime_result iwl8265_join_failure_result(const struct iwl8265_join_transport*);
#endif
#endif
