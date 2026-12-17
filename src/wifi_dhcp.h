#ifndef VORAMNIA_WIFI_DHCP_H
#define VORAMNIA_WIFI_DHCP_H
#include <stddef.h>
#include <stdint.h>

enum wifi_dhcp_error { WIFI_DHCP_OK=0,WIFI_DHCP_BAD_PARAM,WIFI_DHCP_BAD_FRAME,
                       WIFI_DHCP_NAK,WIFI_DHCP_TIMEOUT,WIFI_DHCP_STATE };
enum wifi_dhcp_phase { WIFI_DHCP_IDLE,WIFI_DHCP_DISCOVER_SEND,WIFI_DHCP_OFFER_WAIT,
                       WIFI_DHCP_REQUEST_SEND,WIFI_DHCP_ACK_WAIT,WIFI_DHCP_BOUND,
                       WIFI_DHCP_FAILED };
struct wifi_dhcp_lease {
 uint32_t address,mask,gateway,dns[2],server,lease_seconds;
};
struct wifi_dhcp {
 uint8_t mac[6],phase,error,retries;
 uint32_t xid,offered,server;
 struct wifi_dhcp_lease lease;
};
void wifi_dhcp_start(struct wifi_dhcp*,const uint8_t mac[6],uint32_t xid);
int wifi_dhcp_next(struct wifi_dhcp*,uint8_t*,size_t);
enum wifi_dhcp_error wifi_dhcp_rx(struct wifi_dhcp*,const void*,size_t);
int wifi_dhcp_timeout(struct wifi_dhcp*);
#endif
