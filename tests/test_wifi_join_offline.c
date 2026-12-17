#include "wifi_crypto.h"
#include "wifi_credentials.h"
#include "wifi_join.h"
#include "wifi_dhcp.h"
#include "wifi_dns.h"
#include "wifi_net.h"
#include "wifi_join_fixture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void all_zero_at(const void*p,size_t n,int line){
 const uint8_t*b=p;uint8_t x=0;
 for(size_t i=0;i<n;i++)x|=b[i];
 if(x)fprintf(stderr,"all_zero failed at line %d n=%zu\n",line,n);
 assert(!x);
}
#define all_zero(p,n) all_zero_at((p),(n),__LINE__)
static void begin_fixture(struct wifi_join*j,const char*pass,size_t plen,
                          struct wifi_credentials*c){
 wifi_credentials_init(c);
 c->ssid_len=(uint8_t)sizeof FIX_SSID;memcpy(c->ssid,FIX_SSID,sizeof FIX_SSID);
 c->pass_len=(uint8_t)plen;memcpy(c->pass,pass,plen);
 c->field=WIFI_CRED_FIELD_READY;
 assert(wifi_join_begin(j,c,FIX_BSSID,FIX_STA,6,FIX_SNONCE));
}
static void join_to_msg2(struct wifi_join*j){
 uint8_t out[160];
 assert(wifi_join_next(j,out,sizeof out)==30);
 assert(wifi_join_rx_mgmt(j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==WIFI_JOIN_OK);
 const int alen=wifi_join_next(j,out,sizeof out);
 assert(alen==71&&out[0]==0&&out[1]==0);
 assert(!memcmp(out+30,FIX_SSID,sizeof FIX_SSID));
 assert(wifi_join_rx_mgmt(j,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP)==WIFI_JOIN_OK);
 assert(wifi_join_next(j,out,sizeof out)==0);
 assert(wifi_join_rx_eapol(j,FIX_MSG1,sizeof FIX_MSG1)==WIFI_JOIN_OK);
 assert(j->phase==WIFI_JOIN_EAPOL2_SEND);
}

/* ---- DHCP helpers ---- */
static size_t dhcp_msg(uint8_t*out,unsigned type,uint32_t xid,uint32_t yiaddr,
                       uint32_t server,uint32_t mask,uint32_t router,uint32_t dns,
                       uint32_t lease,const uint8_t mac[6]){
 memset(out,0,300);
 out[0]=2;out[1]=1;out[2]=6;out[3]=0;
 out[4]=(uint8_t)(xid>>24);out[5]=(uint8_t)(xid>>16);out[6]=(uint8_t)(xid>>8);out[7]=(uint8_t)xid;
 out[10]=0x80;
 out[16]=(uint8_t)(yiaddr>>24);out[17]=(uint8_t)(yiaddr>>16);
 out[18]=(uint8_t)(yiaddr>>8);out[19]=(uint8_t)yiaddr;
 memcpy(out+28,mac,6);
 out[236]=99;out[237]=130;out[238]=83;out[239]=99;
 size_t at=240;
 const uint32_t vals[]={yiaddr,server,mask,router,dns,lease};
 const uint8_t opts[]={50,54,1,3,6,51};
 for(unsigned i=0;i<6;i++){
  if(i==0&&type!=2&&type!=5)continue;
  out[at++]=opts[i];out[at++]=4;
  out[at++]=(uint8_t)(vals[i]>>24);out[at++]=(uint8_t)(vals[i]>>16);
  out[at++]=(uint8_t)(vals[i]>>8);out[at++]=(uint8_t)vals[i];
 }
 out[at++]=53;out[at++]=1;out[at++]=(uint8_t)type;
 out[at++]=255;
 return at;
}
static size_t udp_offer(uint8_t*out,size_t cap,unsigned type,uint32_t xid,uint32_t yiaddr,
                        uint32_t server,uint32_t mask,uint32_t router,uint32_t dns,
                        uint32_t lease){
 uint8_t payload[300];
 const size_t plen=dhcp_msg(payload,type,xid,yiaddr,server,mask,router,dns,lease,FIX_STA);
 return (size_t)wifi_net_udp4_build(out,cap,0x1234,server,0xffffffffu,67,68,payload,plen);
}
static void dhcp_fail_case(const uint8_t*reply,size_t len,enum wifi_dhcp_error want){
 struct wifi_dhcp d;
 wifi_dhcp_start(&d,FIX_STA,0x12345678);
 uint8_t out[400];
 assert(wifi_dhcp_next(&d,out,sizeof out)>0);
 assert(wifi_dhcp_rx(&d,reply,len)==want);
 assert(d.phase==WIFI_DHCP_FAILED||((want==WIFI_DHCP_TIMEOUT)&&d.phase==WIFI_DHCP_FAILED));
 assert(wifi_dhcp_next(&d,out,sizeof out)==0);
}

/* ---- DNS helpers ---- */
static size_t dns_query_name(uint8_t*p,size_t cap,const char*host,uint16_t txid){
 memset(p,0,cap);
 p[0]=(uint8_t)(txid>>8);p[1]=(uint8_t)txid;p[2]=1;p[3]=0;p[4]=0;p[5]=1;
 size_t at=12,n=0;
 while(host[n]){
  size_t s=n;
  while(host[n]&&host[n]!='.')n++;
  if(n-s>63||at+1+(n-s)>=cap)return 0;
  p[at++]=(uint8_t)(n-s);
  memcpy(p+at,host+s,n-s);at+=n-s;
  if(host[n]=='.')n++;
 }
 p[at++]=0;
 p[at++]=0;p[at++]=1;p[at++]=0;p[at++]=1;
 return at;
}
static size_t dns_answer_packet(uint8_t*out,size_t cap,uint16_t txid,const char*host,
                                uint32_t ip,unsigned rcode,unsigned qr,unsigned tc,
                                unsigned an,unsigned bad_ptr,unsigned zero_ip){
 const size_t q=dns_query_name(out,cap,host,txid);
 assert(q);
 out[2]=(uint8_t)((qr?0x80:0)|(tc?0x02:0));
 out[3]=(uint8_t)(0x80|(rcode&15));
 out[6]=(uint8_t)(an>>8);out[7]=(uint8_t)an;
 size_t at=q;
 if(an){
  if(bad_ptr){out[at++]=0xc0;out[at++]=0xff;}
  else{out[at++]=0xc0;out[at++]=0x0c;}
  out[at++]=0;out[at++]=1;out[at++]=0;out[at++]=1;
  out[at++]=0;out[at++]=0;out[at++]=0;out[at++]=60;
  out[at++]=0;out[at++]=4;
  const uint32_t v=zero_ip?0:ip;
  out[at++]=(uint8_t)(v>>24);out[at++]=(uint8_t)(v>>16);
  out[at++]=(uint8_t)(v>>8);out[at++]=(uint8_t)v;
 }
 return at;
}

int main(void){
 /* 1. Real fixture crypto vectors against the independent Python generator. */
 uint8_t pmk[32],ptk[48],plain[40];
 wifi_wpa2_pmk(FIX_PASS,sizeof FIX_PASS,FIX_SSID,sizeof FIX_SSID,pmk);
 assert(!memcmp(pmk,FIX_PMK,32));
 wifi_wpa2_ptk(pmk,FIX_BSSID,FIX_STA,FIX_ANONCE,FIX_SNONCE,ptk);
 assert(!memcmp(ptk,FIX_PTK,48));
 wifi_wpa2_pmk(FIX_WRONG_PASS,sizeof FIX_WRONG_PASS,FIX_SSID,sizeof FIX_SSID,pmk);
 assert(!memcmp(pmk,FIX_WRONG_PMK,32));
 const size_t plain_len=wifi_aes_key_unwrap(FIX_PTK+16,FIX_WRAPPED_KDE,sizeof FIX_WRAPPED_KDE,plain,sizeof plain);
 assert(plain_len==24&&!memcmp(plain,FIX_KDE,24));
 uint8_t bad_wrap[32];memcpy(bad_wrap,FIX_WRAPPED_KDE,32);bad_wrap[12]^=1;
 assert(wifi_aes_key_unwrap(FIX_PTK+16,bad_wrap,sizeof bad_wrap,plain,sizeof plain)==0);
 all_zero(plain,sizeof plain);
 puts("PASS: fixture PMK, PTK, RFC 3394 GTK unwrap and integrity failure");

 /* 2. WPA2 success through auth, assoc, 4-way handshake and local wipe. */
 struct wifi_join j;struct wifi_credentials creds;
 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(!memcmp(j.pmk,FIX_PMK,32));
 join_to_msg2(&j);
 uint8_t frame[200];
 int n=wifi_join_next(&j,frame,sizeof frame);
 assert(n==(int)sizeof FIX_MSG2&&!memcmp(frame,FIX_MSG2,sizeof FIX_MSG2));
 assert(wifi_join_rx_eapol(&j,FIX_MSG3,sizeof FIX_MSG3)==WIFI_JOIN_OK);
 assert(j.phase==WIFI_JOIN_EAPOL4_SEND&&j.gtk_len==16&&!memcmp(j.gtk,FIX_GTK,16));
 n=wifi_join_next(&j,frame,sizeof frame);
 assert(n==(int)sizeof FIX_MSG4&&!memcmp(frame,FIX_MSG4,sizeof FIX_MSG4));
 assert(j.phase==WIFI_JOIN_DONE&&j.frames_sent==4&&!memcmp(j.ptk,FIX_PTK,48));
 assert(wifi_join_next(&j,frame,sizeof frame)==0);
 wifi_join_wipe(&j);all_zero(&j,sizeof j);
 wifi_credentials_destroy(&creds);

 /* 3. Wrong passphrase: correct deterministic msg2 differs, msg3 MIC fails. */
 begin_fixture(&j,(const char*)FIX_WRONG_PASS,sizeof FIX_WRONG_PASS,&creds);
 join_to_msg2(&j);
 assert(!memcmp(j.pmk,FIX_WRONG_PMK,32)&&!memcmp(j.ptk,FIX_WRONG_PTK,48));
 n=wifi_join_next(&j,frame,sizeof frame);
 assert(n==(int)sizeof FIX_WRONG_MSG2&&!memcmp(frame,FIX_WRONG_MSG2,sizeof FIX_WRONG_MSG2));
 assert(memcmp(frame,FIX_MSG2,sizeof FIX_MSG2)!=0);
 assert(wifi_join_rx_eapol(&j,FIX_MSG3,sizeof FIX_MSG3)==WIFI_JOIN_BAD_MIC);
 assert(j.phase==WIFI_JOIN_FAILED&&j.error==WIFI_JOIN_BAD_MIC);
 all_zero(j.ptk,sizeof j.ptk);all_zero(j.pmk,sizeof j.pmk);all_zero(j.gtk,sizeof j.gtk);
 assert(wifi_join_next(&j,frame,sizeof frame)==0);
 assert(wifi_join_rx_eapol(&j,FIX_MSG3,sizeof FIX_MSG3)==WIFI_JOIN_BAD_MIC);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 /* 4. Bad MIC, replay, malformed wrapped KDE, wrong nonce, malformed frames. */
 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 uint8_t tmp[200];memcpy(tmp,FIX_MSG3,sizeof FIX_MSG3);tmp[85]^=1;
 assert(wifi_join_rx_eapol(&j,tmp,sizeof FIX_MSG3)==WIFI_JOIN_BAD_MIC);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 memcpy(tmp,FIX_MSG3,sizeof FIX_MSG3);tmp[96]>>=1;tmp[95]^=1; /* wrapped byte -> MIC stale */
 assert(wifi_join_rx_eapol(&j,tmp,sizeof FIX_MSG3)==WIFI_JOIN_BAD_MIC);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 memcpy(tmp,FIX_MSG3,sizeof FIX_MSG3);
 for(unsigned i=9;i<16;i++)tmp[i]=0;
 tmp[16]=6; /* replay below msg1 */
 /* Recompute the MIC so the replay check is what rejects it. */
 memset(tmp+81,0,16);
 {uint8_t mac[20];wifi_hmac_sha1(FIX_PTK,16,tmp,sizeof FIX_MSG3,mac);memcpy(tmp+81,mac,16);}
 assert(wifi_join_rx_eapol(&j,tmp,sizeof FIX_MSG3)==WIFI_JOIN_REPLAY);
 assert(j.phase==WIFI_JOIN_FAILED&&j.error==WIFI_JOIN_REPLAY);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 assert(wifi_join_rx_eapol(&j,FIX_MSG3_BADKDE,sizeof FIX_MSG3_BADKDE)==WIFI_JOIN_BAD_FRAME);
 assert(j.phase==WIFI_JOIN_FAILED&&j.error==WIFI_JOIN_BAD_FRAME);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 memcpy(tmp,FIX_MSG3,sizeof FIX_MSG3);tmp[17]^=1; /* ANonce differs */
 memset(tmp+81,0,16);
 {uint8_t mac[20];wifi_hmac_sha1(FIX_PTK,16,tmp,sizeof FIX_MSG3,mac);memcpy(tmp+81,mac,16);}
 assert(wifi_join_rx_eapol(&j,tmp,sizeof FIX_MSG3)==WIFI_JOIN_BAD_FRAME);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_rx_eapol(&j,FIX_MSG1,sizeof FIX_MSG1)==WIFI_JOIN_STATE);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);
 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_rx_eapol(&j,FIX_MSG1,50)==WIFI_JOIN_BAD_FRAME);
 wifi_join_wipe(&j);
 assert(wifi_join_rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==WIFI_JOIN_STATE);
 wifi_join_wipe(&j);
 all_zero(&j,sizeof j);
 wifi_credentials_destroy(&creds);

 /* Malformed auth/assoc responses and timeout retries. */
 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 memcpy(tmp,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP);tmp[28]=1;
 assert(wifi_join_rx_mgmt(&j,tmp,sizeof FIX_AUTH_RESP)==WIFI_JOIN_REJECTED);
 assert(j.phase==WIFI_JOIN_FAILED);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 memcpy(tmp,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP);tmp[10]^=1; /* wrong SA */
 assert(wifi_join_rx_mgmt(&j,tmp,sizeof FIX_AUTH_RESP)==WIFI_JOIN_BAD_FRAME);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 assert(wifi_join_rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==WIFI_JOIN_OK);
 assert(wifi_join_next(&j,frame,sizeof frame)==71);
 memcpy(tmp,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP);tmp[26]=0x11;
 assert(wifi_join_rx_mgmt(&j,tmp,sizeof FIX_ASSOC_RESP)==WIFI_JOIN_REJECTED);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 assert(wifi_join_rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==WIFI_JOIN_OK);
 assert(wifi_join_next(&j,frame,sizeof frame)==71);
 memcpy(tmp,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP);tmp[24]=0;tmp[25]=0;
 assert(wifi_join_rx_mgmt(&j,tmp,sizeof FIX_ASSOC_RESP)==WIFI_JOIN_WRONG_SECURITY);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 for(int i=0;i<4;i++){
  assert(wifi_join_timeout(&j)==1&&j.phase==WIFI_JOIN_AUTH_SEND);
  assert(wifi_join_next(&j,frame,sizeof frame)==30);
 }
 assert(wifi_join_timeout(&j)==0&&j.phase==WIFI_JOIN_FAILED&&j.error==WIFI_JOIN_TIMEOUT);
 all_zero(j.ptk,sizeof j.ptk);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 join_to_msg2(&j);assert(wifi_join_next(&j,frame,sizeof frame)>0);
 for(int i=0;i<4;i++){
  assert(wifi_join_timeout(&j)==1&&j.phase==WIFI_JOIN_EAPOL2_SEND);
  assert(wifi_join_next(&j,frame,sizeof frame)>0);
 }
 assert(wifi_join_timeout(&j)==0&&j.phase==WIFI_JOIN_FAILED&&j.error==WIFI_JOIN_TIMEOUT);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);

 begin_fixture(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&creds);
 assert(wifi_join_next(&j,frame,sizeof frame)==30);
 assert(wifi_join_rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==WIFI_JOIN_OK);
 assert(wifi_join_next(&j,frame,sizeof frame)==71);
 assert(wifi_join_rx_mgmt(&j,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP)==WIFI_JOIN_OK);
 for(int i=0;i<4;i++)assert(wifi_join_timeout(&j)==1);
 assert(wifi_join_timeout(&j)==0&&j.error==WIFI_JOIN_TIMEOUT);
 wifi_join_wipe(&j);wifi_credentials_destroy(&creds);
 puts("PASS: modeled WPA2 auth/assoc/4-way success, wrong password, bad MIC, replay, malformed KDE and timeouts");

 /* 5. 802.11 data wrapper round trip and malformed frames. */
 uint8_t eth[64],wrapped[128];
 for(unsigned i=0;i<sizeof eth;i++)eth[i]=(uint8_t)(i*3+1);
 n=wifi_dot11_wrap(wrapped,sizeof wrapped,FIX_BSSID,FIX_STA,0,0x0800,eth,sizeof eth);
 assert(n==(int)(32+sizeof eth));
 uint16_t et=0;const uint8_t*pl=0;size_t plen=0;
 assert(wifi_dot11_unwrap(wrapped,(size_t)n,FIX_BSSID,FIX_STA,0,&et,&pl,&plen));
 assert(et==0x0800&&plen==sizeof eth&&!memcmp(pl,eth,plen));
 assert(!wifi_dot11_unwrap(wrapped,(size_t)n,FIX_BSSID,FIX_STA,1,&et,&pl,&plen));
 n=wifi_dot11_wrap(wrapped,sizeof wrapped,FIX_BSSID,FIX_STA,1,0x0806,eth,8);
 assert(n==40&&wifi_dot11_unwrap(wrapped,40,FIX_BSSID,FIX_STA,1,&et,&pl,&plen));
 assert(et==0x0806&&plen==8&&!memcmp(pl,eth,8));
 wrapped[24]^=1;assert(!wifi_dot11_unwrap(wrapped,40,FIX_BSSID,FIX_STA,1,&et,&pl,&plen));
 assert(!wifi_dot11_wrap(wrapped,10,FIX_BSSID,FIX_STA,0,0x0800,eth,8));

 /* 6. DHCPv4 success, wrong server, NAK, malformed and timeout. */
 struct wifi_dhcp dh;
 wifi_dhcp_start(&dh,FIX_STA,0x12345678);
 uint8_t payload[700],ip[800],ip2[800];
 n=wifi_dhcp_next(&dh,payload,sizeof payload);
 assert(n>240&&payload[0]==1&&payload[28]==FIX_STA[0]&&payload[240]==53&&payload[242]==1);
 const size_t ip_len=(size_t)wifi_net_udp4_build(ip,sizeof ip,1,0,0xffffffffu,68,67,payload,(size_t)n);
 assert(ip_len);
 uint32_t sa,da;uint16_t sp,dp;const uint8_t*pp;size_t pn;
 assert(wifi_net_udp4_parse(ip,ip_len,&sa,&da,&sp,&dp,&pp,&pn));
 assert(sa==0&&da==0xffffffffu&&sp==68&&dp==67&&pn==(size_t)n&&!memcmp(pp,payload,(size_t)n));
 /* Wrap in 802.11 and unwrap to exercise the modeled link path. */
 uint8_t radio[900];int rn=wifi_dot11_wrap(radio,sizeof radio,FIX_BSSID,FIX_STA,0,0x0800,ip,ip_len);
 assert(rn>0&&wifi_dot11_unwrap(radio,(size_t)rn,FIX_BSSID,FIX_STA,0,&et,&pl,&plen));
 assert(wifi_net_udp4_parse(pl,plen,&sa,&da,&sp,&dp,&pp,&pn));
 size_t rlen=udp_offer(ip2,sizeof ip2,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
                       wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,1),3600);
 assert(rlen&&wifi_net_udp4_parse(ip2,rlen,&sa,&da,&sp,&dp,&pp,&pn)&&sp==67&&dp==68);
 assert(wifi_dhcp_rx(&dh,pp,pn)==WIFI_DHCP_OK&&dh.phase==WIFI_DHCP_REQUEST_SEND);
 assert(dh.offered==wifi_ip4(192,168,50,23)&&dh.server==wifi_ip4(192,168,50,1));
 n=wifi_dhcp_next(&dh,payload,sizeof payload);
 assert(n>240&&payload[240]==53&&payload[242]==3);
 /* Request carries option 50 (offered address) and option 54 (server id). */
 int saw_req=0,saw_srv=0;
 for(int i=240;i+5<n;i++){
  if(payload[i]==50&&payload[i+1]==4)saw_req=1;
  if(payload[i]==54&&payload[i+1]==4)saw_srv=1;
 }
 assert(saw_req&&saw_srv);
 rlen=udp_offer(ip2,sizeof ip2,5,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
                wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),7200);
 assert(wifi_net_udp4_parse(ip2,rlen,&sa,&da,&sp,&dp,&pp,&pn));
 assert(wifi_dhcp_rx(&dh,pp,pn)==WIFI_DHCP_OK&&dh.phase==WIFI_DHCP_BOUND);
 assert(dh.lease.address==wifi_ip4(192,168,50,23)&&dh.lease.gateway==wifi_ip4(192,168,50,1)&&
        dh.lease.dns[0]==wifi_ip4(192,168,50,53)&&dh.lease.lease_seconds==7200);
 assert(wifi_dhcp_next(&dh,payload,sizeof payload)==0);
 assert(wifi_dhcp_rx(&dh,pp,pn)==WIFI_DHCP_STATE);
 /* NAK, wrong xid/server, bad magic, truncation, bad mask, missing DNS. */
 uint8_t offer_payload[300];
 size_t olen=dhcp_msg(offer_payload,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
                      wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 uint8_t nak_payload[300];
 size_t nlen=dhcp_msg(nak_payload,6,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
                      wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 dhcp_fail_case(nak_payload,nlen,WIFI_DHCP_NAK);
 offer_payload[7]^=1;dhcp_fail_case(offer_payload,olen,WIFI_DHCP_BAD_FRAME);offer_payload[7]^=1;
 uint8_t bad_magic[300];
 olen=dhcp_msg(bad_magic,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
               wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 bad_magic[236]=0;dhcp_fail_case(bad_magic,olen,WIFI_DHCP_BAD_FRAME);
 size_t blen=dhcp_msg(bad_magic,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
               wifi_ip4(0,255,0,255),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 dhcp_fail_case(bad_magic,blen,WIFI_DHCP_BAD_FRAME);
 blen=dhcp_msg(bad_magic,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
               wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),0,3600,FIX_STA);
 dhcp_fail_case(bad_magic,blen,WIFI_DHCP_BAD_FRAME);
 dhcp_fail_case(offer_payload,100,WIFI_DHCP_BAD_FRAME);
 blen=dhcp_msg(bad_magic,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
               wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 dhcp_fail_case(bad_magic,blen-1,WIFI_DHCP_BAD_FRAME); /* missing end option */
 /* ACK with a different server identity is refused. */
 wifi_dhcp_start(&dh,FIX_STA,0x12345678);
 n=wifi_dhcp_next(&dh,payload,sizeof payload);
 blen=dhcp_msg(bad_magic,2,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),
               wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 assert(wifi_dhcp_rx(&dh,bad_magic,blen)==WIFI_DHCP_OK);
 n=wifi_dhcp_next(&dh,payload,sizeof payload);
 uint8_t ack_bad[300];
 size_t ablen=dhcp_msg(ack_bad,5,0x12345678,wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,2),
                wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,FIX_STA);
 assert(wifi_dhcp_rx(&dh,ack_bad,ablen)==WIFI_DHCP_BAD_FRAME&&dh.phase==WIFI_DHCP_FAILED);
 /* timeout retry loop */
 wifi_dhcp_start(&dh,FIX_STA,0x12345678);
 for(int i=0;i<4;i++){
  assert(wifi_dhcp_next(&dh,payload,sizeof payload)>0);
  assert(wifi_dhcp_timeout(&dh)==1&&dh.phase==WIFI_DHCP_DISCOVER_SEND);
 }
 assert(wifi_dhcp_next(&dh,payload,sizeof payload)>0);
 assert(wifi_dhcp_timeout(&dh)==0&&dh.phase==WIFI_DHCP_FAILED&&dh.error==WIFI_DHCP_TIMEOUT);
 puts("PASS: modeled DHCPv4 DISCOVER/OFFER/REQUEST/ACK, NAK, malformed replies and timeout");

 /* 7. DNS A query, response and malformed compression. */
 struct wifi_dns dn;
 assert(wifi_dns_hostname_valid("orbit.test",10));
 assert(wifi_dns_hostname_valid("a-b.example",11));
 assert(!wifi_dns_hostname_valid("",0));
 assert(!wifi_dns_hostname_valid("bad..name",9));
 assert(!wifi_dns_hostname_valid("-bad.test",9));
 assert(!wifi_dns_hostname_valid("bad-.test",9));
 assert(!wifi_dns_hostname_valid("trailing.test.",14));
 char longhost[260];memset(longhost,'a',64);longhost[64]='.';memcpy(longhost+65,"test",4);longhost[69]=0;
 assert(!wifi_dns_hostname_valid(longhost,69));
 wifi_dns_start(&dn,"orbit.test",0xbeef);
 assert(dn.phase==WIFI_DNS_SEND);
 n=wifi_dns_next(&dn,payload,sizeof payload);
 assert(n>12&&payload[0]==0xbe&&payload[1]==0xef&&payload[2]==1&&payload[4]==0&&payload[5]==1);
 assert(payload[12]==5&&!memcmp(payload+13,"orbit",5)&&payload[18]==4&&!memcmp(payload+19,"test",4));
 assert(dn.phase==WIFI_DNS_WAIT&&wifi_dns_next(&dn,payload,sizeof payload)==0);
 uint8_t dresp[300];
 size_t dlen=dns_answer_packet(dresp,sizeof dresp,0xbeef,"ORBIT.test",wifi_ip4(203,0,113,7),0,1,0,1,0,0);
 assert(dlen&&wifi_dns_rx(&dn,dresp,dlen)==WIFI_DNS_OK&&dn.phase==WIFI_DNS_DONE);
 assert(dn.address==wifi_ip4(203,0,113,7));
 assert(wifi_dns_rx(&dn,dresp,dlen)==WIFI_DNS_STATE);
 struct {uint16_t id;unsigned rcode,qr,tc,an,ptr,zero;enum wifi_dns_error want;} dcases[]={
  {0xbeef,3,1,0,1,0,0,WIFI_DNS_BAD_FRAME}, /* NXDOMAIN */
  {0xbeef,0,0,0,1,0,0,WIFI_DNS_BAD_FRAME}, /* not a response */
  {0xbeef,0,1,1,1,0,0,WIFI_DNS_BAD_FRAME}, /* truncated */
  {0xbeef,0,1,0,0,0,0,WIFI_DNS_BAD_FRAME}, /* no answers */
  {0xbeef,0,1,0,1,1,0,WIFI_DNS_BAD_FRAME}, /* pointer out of range */
  {0xbeef,0,1,0,1,0,1,WIFI_DNS_BAD_FRAME}, /* zero A */
  {0x1234,0,1,0,1,0,0,WIFI_DNS_BAD_FRAME}, /* wrong id */
 };
 for(unsigned i=0;i<sizeof dcases/sizeof dcases[0];i++){
  wifi_dns_start(&dn,"orbit.test",0xbeef);
  n=wifi_dns_next(&dn,payload,sizeof payload);
  dlen=dns_answer_packet(dresp,sizeof dresp,dcases[i].id,"orbit.test",wifi_ip4(203,0,113,7),
                         dcases[i].rcode,dcases[i].qr,dcases[i].tc,dcases[i].an,dcases[i].ptr,dcases[i].zero);
  assert(wifi_dns_rx(&dn,dresp,dlen)==dcases[i].want&&dn.phase==WIFI_DNS_FAILED);
  assert(wifi_dns_next(&dn,payload,sizeof payload)==0);
 }
 wifi_dns_start(&dn,"orbit.test",0xbeef);
 n=wifi_dns_next(&dn,payload,sizeof payload);
 for(int i=0;i<4;i++){
  assert(wifi_dns_timeout(&dn)==1&&dn.phase==WIFI_DNS_SEND);
  assert(wifi_dns_next(&dn,payload,sizeof payload)>0);
 }
 assert(wifi_dns_timeout(&dn)==0&&dn.phase==WIFI_DNS_FAILED&&dn.error==WIFI_DNS_TIMEOUT);
 (void)udp_offer;
 puts("PASS: modeled DNS A query/response, name validation, malformed replies and timeout");

 /* 8. IPv4/UDP/ICMP reachability check and malformed packets. */
 const uint32_t client_ip=wifi_ip4(192,168,50,23),remote=wifi_ip4(203,0,113,7);
 uint8_t ping[64]="VORA-PING-40";
 struct wifi_icmp ic;
 wifi_icmp_start(&ic,client_ip,remote,0x4040,1,ping,12);
 n=wifi_icmp_build(&ic,ip,sizeof ip);
 assert(n==40&&ic.phase==WIFI_ICMP_WAIT);
 assert((ip[0]>>4)==4&&ip[9]==1&&wifi_net_checksum(ip,20)==0);
 assert(ip[20]==8&&ip[21]==0&&wifi_net_checksum(ip+20,(size_t)n-20)==0);
 /* Build a modeled echo reply. */
 memcpy(ip2,ip,(size_t)n);
 memset(ip2+12,0,8);
 ip2[12]=(uint8_t)(remote>>24);ip2[13]=(uint8_t)(remote>>16);ip2[14]=(uint8_t)(remote>>8);ip2[15]=(uint8_t)remote;
 ip2[16]=(uint8_t)(client_ip>>24);ip2[17]=(uint8_t)(client_ip>>16);ip2[18]=(uint8_t)(client_ip>>8);ip2[19]=(uint8_t)client_ip;
 ip2[20]=0;ip2[22]=0;ip2[23]=0;ip2[10]=0;ip2[11]=0;
 uint16_t csum=wifi_net_checksum(ip2+20,(size_t)n-20);
 ip2[22]=(uint8_t)(csum>>8);ip2[23]=(uint8_t)csum;
 csum=wifi_net_checksum(ip2,20);
 ip2[10]=(uint8_t)(csum>>8);ip2[11]=(uint8_t)csum;
 assert(wifi_icmp_rx(&ic,ip2,(size_t)n)==WIFI_ICMP_OK&&ic.phase==WIFI_ICMP_DONE);
 assert(wifi_icmp_rx(&ic,ip2,(size_t)n)==WIFI_ICMP_STATE);
 /* malformed replies */
 struct {int mut;enum wifi_icmp_error want;} ics[]={
  {1,WIFI_ICMP_BAD_FRAME}, /* ip version */
  {2,WIFI_ICMP_BAD_FRAME}, /* ip checksum */
  {3,WIFI_ICMP_BAD_FRAME}, /* icmp checksum */
  {4,WIFI_ICMP_BAD_FRAME}, /* wrong source/dest */
  {5,WIFI_ICMP_BAD_FRAME}, /* wrong id */
  {6,WIFI_ICMP_BAD_FRAME}, /* truncated */
 };
 for(unsigned i=0;i<sizeof ics/sizeof ics[0];i++){
  wifi_icmp_start(&ic,client_ip,remote,0x4040,1,ping,12);
  n=wifi_icmp_build(&ic,ip,sizeof ip);
  memcpy(ip2,ip,(size_t)n);
  memset(ip2+12,0,8);
  ip2[12]=(uint8_t)(remote>>24);ip2[13]=(uint8_t)(remote>>16);ip2[14]=(uint8_t)(remote>>8);ip2[15]=(uint8_t)remote;
  ip2[16]=(uint8_t)(client_ip>>24);ip2[17]=(uint8_t)(client_ip>>16);ip2[18]=(uint8_t)(client_ip>>8);ip2[19]=(uint8_t)client_ip;
  ip2[20]=0;ip2[22]=0;ip2[23]=0;ip2[10]=0;ip2[11]=0;
  csum=wifi_net_checksum(ip2+20,(size_t)n-20);ip2[22]=(uint8_t)(csum>>8);ip2[23]=(uint8_t)csum;
  csum=wifi_net_checksum(ip2,20);ip2[10]=(uint8_t)(csum>>8);ip2[11]=(uint8_t)csum;
  size_t rlen2=(size_t)n;
  if(ics[i].mut==1)ip2[0]^=0x10;
  if(ics[i].mut==2)ip2[10]^=1;
  if(ics[i].mut==3)ip2[23]^=1;
  if(ics[i].mut==4){ip2[16]^=1;ip2[10]=0;ip2[11]=0;csum=wifi_net_checksum(ip2,20);ip2[10]=(uint8_t)(csum>>8);ip2[11]=(uint8_t)csum;}
  if(ics[i].mut==5){ip2[24]^=1;ip2[22]=0;ip2[23]=0;csum=wifi_net_checksum(ip2+20,rlen2-20);ip2[22]=(uint8_t)(csum>>8);ip2[23]=(uint8_t)csum;}
  if(ics[i].mut==6)rlen2-=4;
  assert(wifi_icmp_rx(&ic,ip2,rlen2)==ics[i].want&&ic.phase==WIFI_ICMP_FAILED);
 }
 wifi_icmp_start(&ic,client_ip,remote,0x4040,1,ping,12);
 n=wifi_icmp_build(&ic,ip,sizeof ip);
 for(int i=0;i<4;i++){
  assert(wifi_icmp_timeout(&ic)==1&&ic.phase==WIFI_ICMP_SEND);
  assert(wifi_icmp_build(&ic,ip,sizeof ip)==n);
 }
 assert(wifi_icmp_timeout(&ic)==0&&ic.phase==WIFI_ICMP_FAILED&&ic.error==WIFI_ICMP_TIMEOUT);
 /* UDP/IP malformed checks. */
 uint8_t dgram[64];
 size_t dg=(size_t)wifi_net_udp4_build(dgram,sizeof dgram,7,client_ip,remote,1234,53,"DNSQ",4);
 assert(dg==32);
 assert(wifi_net_udp4_parse(dgram,dg,&sa,&da,&sp,&dp,&pp,&pn)&&sa==client_ip&&da==remote&&sp==1234&&dp==53&&pn==4);
 dgram[12]^=1;assert(!wifi_net_udp4_parse(dgram,dg,&sa,&da,&sp,&dp,&pp,&pn));dgram[12]^=1;
 dgram[26]^=1;assert(!wifi_net_udp4_parse(dgram,dg,&sa,&da,&sp,&dp,&pp,&pn));dgram[26]^=1;
 dgram[6]=0x20;assert(!wifi_net_udp4_parse(dgram,dg,&sa,&da,&sp,&dp,&pp,&pn));dgram[6]=0;
 assert(!wifi_net_udp4_parse(dgram,dg-1,&sa,&da,&sp,&dp,&pp,&pn));
 dgram[9]=6;assert(!wifi_net_udp4_parse(dgram,dg,&sa,&da,&sp,&dp,&pp,&pn));
 puts("PASS: modeled IPv4/UDP/ICMP echo reachability, checksum validation, malformed replies and timeout");
 puts("PASS: all off-device Wi-Fi join, DHCP, DNS and reachability protocol checks passed");
 return 0;
}
