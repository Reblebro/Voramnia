#ifndef VORAMNIA_IWL8265_JOIN_TRANSPORT_H
#define VORAMNIA_IWL8265_JOIN_TRANSPORT_H
#include "wifi_credentials.h"
#include "wifi_join.h"
#include "wifi_dhcp.h"
#include "wifi_dns.h"
#include "wifi_net.h"
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "wifi_update.h"
#endif

/* Bounded active-station join for the 8265 legacy TX API.  The transport
 * owns only protocol state and wire builders; the command/hardware layer
 * owns every DMA window, ring write, doorbell and shutdown check. */
enum iwl_join_step {
 IWL_JOIN_FAILED,
 IWL_JOIN_MAC_CTX,
 IWL_JOIN_PHY_CTX,
 IWL_JOIN_ADD_STA,
 IWL_JOIN_SCD_MGMT,
 IWL_JOIN_AUTH_TX,
 IWL_JOIN_AUTH_WAIT,
 IWL_JOIN_ASSOC_TX,
 IWL_JOIN_ASSOC_WAIT,
 IWL_JOIN_MAC_ASSOC,
 IWL_JOIN_EAPOL1_WAIT,
 IWL_JOIN_EAPOL2_TX,
 IWL_JOIN_EAPOL3_WAIT,
 IWL_JOIN_PTK_INSTALL,
 IWL_JOIN_GTK_INSTALL,
 IWL_JOIN_EAPOL4_TX,
 IWL_JOIN_SCD_DATA,
 IWL_JOIN_DHCP_TX,
 IWL_JOIN_DHCP_WAIT,
 IWL_JOIN_DNS_TX,
 IWL_JOIN_DNS_WAIT,
 IWL_JOIN_ICMP_TX,
 IWL_JOIN_ICMP_WAIT,
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 IWL_JOIN_UPDATE_DNS_TX,
 IWL_JOIN_UPDATE_DNS_WAIT,
 IWL_JOIN_UPDATE_TCP_TX,
 IWL_JOIN_UPDATE_TCP_WAIT,
#endif
 IWL_JOIN_DONE
};
enum iwl_join_error {
 IWL_JOIN_ERR_NONE,
 IWL_JOIN_ERR_REJECTED,
 IWL_JOIN_ERR_TIMEOUT,
 IWL_JOIN_ERR_BAD_FRAME,
 IWL_JOIN_ERR_BAD_MIC,
 IWL_JOIN_ERR_WRONG_SECURITY,
 IWL_JOIN_ERR_REPLAY,
 IWL_JOIN_ERR_BAD_PARAM,
 IWL_JOIN_ERR_STATE
};
enum {
 IWL_JOIN_TFD_BYTES=128, IWL_JOIN_SLOTS=256,
 IWL_JOIN_RING_BYTES=IWL_JOIN_SLOTS*IWL_JOIN_TFD_BYTES,
 IWL_JOIN_RING_TOTAL=2*IWL_JOIN_RING_BYTES,
 IWL_JOIN_FRAME_BYTES=4096, IWL_JOIN_FRAMES=16,
 IWL_JOIN_FRAME_TOTAL=IWL_JOIN_FRAME_BYTES*IWL_JOIN_FRAMES,
 IWL_JOIN_STAGE_BYTES=IWL_JOIN_RING_TOTAL+IWL_JOIN_FRAME_TOTAL,
 IWL_JOIN_TX_MAX=2048
};
struct iwl_join_tx {
 uint8_t frame[IWL_JOIN_TX_MAX];
 size_t frame_len;
 uint8_t queue,tid,sec_ctl,encrypted;
};
struct iwl8265_join_transport {
 struct wifi_join join;
 struct wifi_dhcp dhcp;
 struct wifi_dns dns;
 struct wifi_icmp icmp;
 uint8_t bssid[6],sta[6],channel,tx_ant,rx_ant;
 uint8_t assoc_id[2];
 uint64_t epoch;
 unsigned pending,tx_count;
 uint8_t op,group,error,failed_step;
 enum iwl_join_step step;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 struct wifi_dns update_dns;
 struct wifi_update update;
 struct wifi_update_request update_request;
 uint8_t update_enabled,update_status,update_stage;
#endif
};
int iwl8265_join_begin(struct iwl8265_join_transport*,const struct wifi_credentials*,
 const uint8_t bssid[6],uint8_t channel,const uint8_t sta[6],const uint8_t snonce[32],
 uint8_t tx_ant,uint8_t rx_ant,uint64_t epoch);
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
/* Manual owner action only: fetch and stage a signed package after ICMP. */
int iwl8265_join_set_update(struct iwl8265_join_transport*,const struct wifi_update_request*);
#endif
int iwl8265_join_command_ready(const struct iwl8265_join_transport*);
int iwl8265_join_tx_ready(const struct iwl8265_join_transport*);
int iwl8265_join_waiting(const struct iwl8265_join_transport*);
int iwl8265_join_build_command(struct iwl8265_join_transport*,uint8_t*,size_t,
 uint8_t*,uint8_t*,unsigned*);
int iwl8265_join_ack(struct iwl8265_join_transport*,unsigned,unsigned,const void*,size_t);
int iwl8265_join_next_tx(struct iwl8265_join_transport*,struct iwl_join_tx*);
int iwl8265_join_rx_frame(struct iwl8265_join_transport*,const void*,size_t);
int iwl8265_join_page(struct iwl8265_join_transport*,const void*,size_t);
int iwl8265_join_timeout(struct iwl8265_join_transport*);
enum iwl_join_step iwl8265_join_reported_stage(const struct iwl8265_join_transport*);
void iwl8265_join_wipe(struct iwl8265_join_transport*);
#endif
