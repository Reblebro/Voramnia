#ifndef VORAMNIA_IWL8265_SURVEY_TRANSPORT_H
#define VORAMNIA_IWL8265_SURVEY_TRANSPORT_H
#include "iwl8265_scan_rx.h"
#include "iwl8265_calibration.h"

enum iwl_survey_step {
 IWL_SURVEY_FAILED,IWL_SURVEY_DQA,IWL_SURVEY_MCC,IWL_SURVEY_AUX,
 IWL_SURVEY_PHY,IWL_SURVEY_CONFIG,IWL_SURVEY_REQUEST,IWL_SURVEY_LISTEN,IWL_SURVEY_READY
};
enum { IWL_SURVEY_AUX_ID=1, IWL_SURVEY_LIMIT=8, IWL_SURVEY_CONFIG_BYTES=96 };
#define IWL_SURVEY_BOOT_POLICY UINT64_C(0x421) /* passively listen on 1, 6 and 11 only */
struct iwl_survey_view {
 unsigned count;
 char name[IWL_SURVEY_LIMIT][33];
};
struct iwl8265_survey_transport {
 struct iwl8265_scan_survey survey;
 struct iwl8265_scan_request request;
 struct iwl8265_scan_rx rx;
 struct iwl8265_scan_board board;
 const struct iwl8265_fw_profile *profile;
 uint64_t epoch,policy,channels;
 unsigned pending,early_complete;
 uint8_t op,group;
 enum iwl_survey_step step;
};
int iwl8265_survey_begin(struct iwl8265_survey_transport*,const struct iwl8265_fw_profile*,
 const struct iwl8265_scan_board*,const struct iwl8265_calibration*,uint64_t,uint64_t policy);
int iwl8265_survey_build(struct iwl8265_survey_transport*,uint8_t *out,size_t cap,
 uint8_t*op,uint8_t*group,unsigned*length);
int iwl8265_survey_ack(struct iwl8265_survey_transport*,unsigned op,unsigned group,const void*,size_t);
int iwl8265_survey_page(struct iwl8265_survey_transport*,const void*,size_t);
void iwl8265_survey_wipe(struct iwl8265_survey_transport*);
int iwl8265_survey_present(const struct iwl8265_survey_transport*,struct iwl_survey_view*);
#endif
