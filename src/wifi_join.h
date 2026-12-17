#ifndef VORAMNIA_WIFI_JOIN_H
#define VORAMNIA_WIFI_JOIN_H
#include "wifi_credentials.h"

enum wifi_join_phase {
 WIFI_JOIN_IDLE,WIFI_JOIN_AUTH_SEND,WIFI_JOIN_AUTH_WAIT,
 WIFI_JOIN_ASSOC_SEND,WIFI_JOIN_ASSOC_WAIT,
 WIFI_JOIN_EAPOL1_WAIT,WIFI_JOIN_EAPOL2_SEND,WIFI_JOIN_EAPOL3_WAIT,
 WIFI_JOIN_EAPOL4_SEND,WIFI_JOIN_DONE,WIFI_JOIN_FAILED
};
enum wifi_join_error {
 WIFI_JOIN_OK=0,WIFI_JOIN_BAD_PARAM,WIFI_JOIN_BAD_FRAME,WIFI_JOIN_REJECTED,
 WIFI_JOIN_BAD_MIC,WIFI_JOIN_REPLAY,WIFI_JOIN_WRONG_SECURITY,
 WIFI_JOIN_TIMEOUT,WIFI_JOIN_NO_KEY,WIFI_JOIN_STATE
};
struct wifi_join {
 uint8_t bssid[6],sta[6],ssid[32];
 uint8_t ssid_len,channel,phase,error,retries;
 uint8_t pmk[32],ptk[48],anonce[32],snonce[32],gtk[32];
 uint8_t gtk_len,gtk_key_id;
 uint64_t replay;
 unsigned frames_sent;
};
/* Starts Open System authentication for a WPA2-PSK network after a verified
 * local survey match. snonce must come from a platform random source. */
int wifi_join_begin(struct wifi_join*,const struct wifi_credentials*,
                    const uint8_t bssid[6],const uint8_t sta[6],uint8_t channel,
                    const uint8_t snonce[32]);
/* Emit the next outbound 802.11 management frame or EAPOL payload.
 * Returns bytes written, 0 when waiting/done/failed, or -1 on error. */
int wifi_join_next(struct wifi_join*,uint8_t*,size_t);
/* Feed one 802.11 authentication/association response frame. */
enum wifi_join_error wifi_join_rx_mgmt(struct wifi_join*,const void*,size_t);
/* Feed one EAPOL-Key frame (starting at the 4-byte EAPOL header). */
enum wifi_join_error wifi_join_rx_eapol(struct wifi_join*,const void*,size_t);
/* One elapsed wait window. Returns 1 when a retry was armed, 0 on failure. */
int wifi_join_timeout(struct wifi_join*);
void wifi_join_wipe(struct wifi_join*);

/* 802.11 data-frame wrapper for EAPOL and post-association MSDUs. This is the
 * modeled MSDU link; hardware CCMP/TX setup remains a separate guarded step. */
enum { WIFI_ETH_EAPOL=0x888e, WIFI_ETH_IPV4=0x0800 };
int wifi_dot11_wrap(uint8_t*,size_t,const uint8_t bssid[6],const uint8_t sta[6],
                    int from_ap,uint16_t ethertype,const void*,size_t);
int wifi_dot11_unwrap(const uint8_t*,size_t,const uint8_t bssid[6],const uint8_t sta[6],
                      int from_ap,uint16_t*ethertype,const uint8_t**,size_t*);
#endif
