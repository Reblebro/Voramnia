#ifndef VORAMNIA_WIFI_DNS_H
#define VORAMNIA_WIFI_DNS_H
#include <stddef.h>
#include <stdint.h>

enum wifi_dns_error { WIFI_DNS_OK=0,WIFI_DNS_BAD_PARAM,WIFI_DNS_BAD_FRAME,
                      WIFI_DNS_TIMEOUT,WIFI_DNS_STATE };
enum wifi_dns_phase { WIFI_DNS_IDLE,WIFI_DNS_SEND,WIFI_DNS_WAIT,WIFI_DNS_DONE,WIFI_DNS_FAILED };
struct wifi_dns {
 char hostname[254];
 uint16_t txid;
 uint8_t host_len,phase,error,retries;
 uint32_t address;
};
int wifi_dns_hostname_valid(const char*,size_t);
void wifi_dns_start(struct wifi_dns*,const char*,uint16_t txid);
int wifi_dns_next(struct wifi_dns*,uint8_t*,size_t);
enum wifi_dns_error wifi_dns_rx(struct wifi_dns*,const void*,size_t);
int wifi_dns_timeout(struct wifi_dns*);
#endif
