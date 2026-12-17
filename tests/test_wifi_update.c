#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wifi_update.h"
#include "wifi_net.h"

static void parse_ok(const char*text,const char*host,uint16_t port,const char*path,
                     uint32_t ip,int has_ip){
 struct wifi_update_url u;uint8_t status=0xff;
 assert(wifi_update_parse_url(text,&u,&status));
 assert(status==WU_IDLE);
 assert(!strcmp(u.host,host));
 assert(u.port==port);
 assert(!strcmp(u.path,path));
 assert(u.ip==ip);
 assert(u.has_ip==has_ip);
}
static void parse_bad(const char*text,uint8_t want){
 struct wifi_update_url u;uint8_t status=0xff;
 assert(!wifi_update_parse_url(text,&u,&status));
 assert(status==want);
}

int main(void){
 parse_ok("http://127.0.0.1:8080/voramnia","127.0.0.1",8080,"/voramnia/",0x7f000001u,1);
 parse_ok("http://127.0.0.1/","127.0.0.1",80,"/",0x7f000001u,1);
 parse_ok("http://example.com","example.com",80,"/",0,0);
 parse_ok("http://example.com/a/b/","example.com",80,"/a/b/",0,0);
 parse_ok("http://example.com:65535/x","example.com",65535,"/x/",0,0);
 parse_ok("http://example.com:1/x","example.com",1,"/x/",0,0);
 parse_ok("http://example.com/a/b","example.com",80,"/a/b/",0,0);
 parse_bad("https://example.com/",WU_HTTPS_UNSUPPORTED);
 parse_bad("HTTPS://example.com/",WU_BAD_URL);
 parse_bad("HTTP://example.com/",WU_BAD_URL);
 parse_bad("http://example.com:65536/",WU_BAD_URL);
 parse_bad("http://example.com/?x",WU_BAD_URL);
 parse_bad("http://example.com?x",WU_BAD_URL);
 parse_bad("http://example.com/#frag",WU_BAD_URL);
 parse_bad("ftp://example.com/",WU_BAD_URL);
 parse_bad("http://user@example.com/",WU_BAD_URL);
 parse_bad("http://example.com/?x=1",WU_BAD_URL);
 parse_bad("http://example.com/#x",WU_BAD_URL);
 parse_bad("http://example.com:0/",WU_BAD_URL);
 parse_bad("http://example.com:70000/",WU_BAD_URL);
 parse_bad("http://example.com:80:90/",WU_BAD_URL);
 parse_bad("http:///path",WU_BAD_URL);
 parse_bad("http://",WU_BAD_URL);
 parse_bad("",WU_BAD_URL);
 parse_bad(0,WU_BAD_URL);

 uint8_t pkt[256];
 const char*req="GET /voramnia/manifest.bin HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
 const size_t req_len=strlen(req);
 const int n=wifi_net_tcp4_build(pkt,sizeof pkt,0x1234,0x0a000001u,0x0a000002u,
                                 49152,8080,0x11223344u,0x55667788u,
                                 WIFI_TCP_PSH|WIFI_TCP_ACK,65535,req,req_len);
 assert(n==(int)(40+req_len));
 uint32_t src=0,dst=0,seq=0,ack=0;uint16_t sport=0,dport=0,window=0;
 uint8_t flags=0;const uint8_t*payload=0;size_t plen=0;
 assert(wifi_net_tcp4_parse(pkt,(size_t)n,&src,&dst,&sport,&dport,&seq,&ack,&flags,&window,
                            &payload,&plen));
 assert(src==0x0a000001u&&dst==0x0a000002u);
 assert(sport==49152&&dport==8080);
 assert(seq==0x11223344u&&ack==0x55667788u);
 assert(flags==(WIFI_TCP_PSH|WIFI_TCP_ACK));
 assert(window==65535);
 assert(plen==req_len&&!memcmp(payload,req,req_len));

 /* A corrupted TCP checksum must be refused. */
 pkt[20+16]^=0x01;
 assert(!wifi_net_tcp4_parse(pkt,(size_t)n,&src,&dst,&sport,&dport,&seq,&ack,&flags,&window,
                             &payload,&plen));
 pkt[20+16]^=0x01;
 /* A zero TCP checksum must be refused. */
 pkt[20+16]=0;pkt[20+17]=0;
 assert(!wifi_net_tcp4_parse(pkt,(size_t)n,&src,&dst,&sport,&dport,&seq,&ack,&flags,&window,
                             &payload,&plen));

 assert(wifi_update_status_text(WU_STAGED)!=0);
 assert(wifi_update_status_text(WU_REDIRECT_REFUSED)!=0);
 assert(wifi_update_stage_text(WU_STAGE_DONE)!=0);
 puts("PASS: update URL policy, TCP codec/checksum, and status text");
 return 0;
}
