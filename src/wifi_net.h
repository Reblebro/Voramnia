#ifndef VORAMNIA_WIFI_NET_H
#define VORAMNIA_WIFI_NET_H
#include <stddef.h>
#include <stdint.h>

static inline uint32_t wifi_ip4(unsigned a,unsigned b,unsigned c,unsigned d){
 return ((uint32_t)(a&255)<<24)|((uint32_t)(b&255)<<16)|((uint32_t)(c&255)<<8)|(d&255);
}
uint16_t wifi_net_checksum(const void*,size_t);
/* Build and validate IPv4/UDP datagrams with real header and UDP checksums. */
int wifi_net_udp4_build(uint8_t*,size_t,uint16_t id,uint32_t src,uint32_t dst,
                        uint16_t sport,uint16_t dport,const void*,size_t);
int wifi_net_udp4_parse(const void*,size_t,uint32_t*,uint32_t*,uint16_t*,uint16_t*,
                        const uint8_t**,size_t*);
/* Bounded IPv4/TCP segments with real header and TCP checksums. */
enum { WIFI_TCP_FIN=0x01, WIFI_TCP_SYN=0x02, WIFI_TCP_RST=0x04,
       WIFI_TCP_PSH=0x08, WIFI_TCP_ACK=0x10 };
int wifi_net_tcp4_build(uint8_t*,size_t,uint16_t,uint32_t,uint32_t,uint16_t,uint16_t,
                        uint32_t,uint32_t,uint8_t,uint16_t,const void*,size_t);
int wifi_net_tcp4_parse(const void*,size_t,uint32_t*,uint32_t*,uint16_t*,uint16_t*,
                        uint32_t*,uint32_t*,uint8_t*,uint16_t*,const uint8_t**,size_t*);

enum wifi_icmp_error { WIFI_ICMP_OK=0,WIFI_ICMP_BAD_PARAM,WIFI_ICMP_BAD_FRAME,
                       WIFI_ICMP_TIMEOUT,WIFI_ICMP_STATE };
enum wifi_icmp_phase { WIFI_ICMP_IDLE,WIFI_ICMP_SEND,WIFI_ICMP_WAIT,
                       WIFI_ICMP_DONE,WIFI_ICMP_FAILED };
struct wifi_icmp {
 uint32_t src,dst;
 uint16_t id,seq;
 uint8_t payload[32],payload_len,phase,error,retries;
};
void wifi_icmp_start(struct wifi_icmp*,uint32_t src,uint32_t dst,uint16_t id,uint16_t seq,
                     const void*,size_t);
int wifi_icmp_build(struct wifi_icmp*,uint8_t*,size_t);
enum wifi_icmp_error wifi_icmp_rx(struct wifi_icmp*,const void*,size_t);
int wifi_icmp_timeout(struct wifi_icmp*);
#endif
