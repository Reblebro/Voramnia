#include "iwl8265_join_transport.h"
#include "iwl8265_cmd_hw.h"
#include "iwl8265_command.h"
#include "wifi_join_fixture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w16be(uint8_t*p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void w32(uint8_t*p,uint32_t v){w16(p,v&65535u);w16(p+2,v>>16);}
static void copy(uint8_t*d,const uint8_t*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}
static void all_zero(const void*p,size_t n){
 const uint8_t*b=p;uint8_t x=0;for(size_t i=0;i<n;i++)x|=b[i];assert(!x);
}
static void begin(struct iwl8265_join_transport*j,const char*pass,size_t plen,
                  struct wifi_credentials*c){
 wifi_credentials_init(c);
 c->ssid_len=(uint8_t)sizeof FIX_SSID;copy(c->ssid,FIX_SSID,sizeof FIX_SSID);
 c->pass_len=(uint8_t)plen;copy(c->pass,(const uint8_t*)pass,plen);
 c->field=WIFI_CRED_FIELD_READY;
 assert(iwl8265_join_begin(j,c,FIX_BSSID,6,FIX_STA,FIX_SNONCE,3,3,819));
}
static size_t fw_mpdu(uint8_t*out,const uint8_t*frame,size_t flen,uint32_t status){
 out[0]=0xc1;out[1]=0;out[2]=0x00;out[3]=0x80;
 w16(out+4,(unsigned)flen);w16(out+6,0);
 copy(out+8,frame,flen);
 w32(out+8+flen,status);
 return 8+flen+4;
}
static int rx_mgmt(struct iwl8265_join_transport*j,const uint8_t*frame,size_t flen){
 uint8_t pkt[512];
 const size_t n=fw_mpdu(pkt,frame,flen,3);
 return iwl8265_join_rx_frame(j,pkt,n);
}
static int rx_data(struct iwl8265_join_transport*j,const uint8_t*bssid,const uint8_t*sta,
                   uint16_t ethertype,const void*payload,size_t plen,int encrypted){
 uint8_t frame[2048],pkt[2100];
 int n=wifi_dot11_wrap(frame,sizeof frame,bssid,sta,1,ethertype,payload,plen);
 assert(n>0);
 if(encrypted)frame[1]|=0x40;
 const uint32_t status=encrypted?(3u|(1u<<3)|(1u<<5)|(1u<<6)|(2u<<8)|(1u<<11)):3u;
 const size_t pn=fw_mpdu(pkt,frame,(size_t)n,status);
 return iwl8265_join_rx_frame(j,pkt,pn);
}
static size_t dhcp_msg(uint8_t*out,unsigned type,uint32_t xid,uint32_t yiaddr,
                       uint32_t server,uint32_t mask,uint32_t router,uint32_t dns,
                       uint32_t lease,const uint8_t mac[6]){
 memset(out,0,300);
 out[0]=2;out[1]=1;out[2]=6;out[3]=0;
 out[4]=(uint8_t)(xid>>24);out[5]=(uint8_t)(xid>>16);out[6]=(uint8_t)(xid>>8);out[7]=(uint8_t)xid;
 out[10]=0x80;
 out[16]=(uint8_t)(yiaddr>>24);out[17]=(uint8_t)(yiaddr>>16);
 out[18]=(uint8_t)(yiaddr>>8);out[19]=(uint8_t)yiaddr;
 copy(out+28,mac,6);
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
static int rx_dhcp(struct iwl8265_join_transport*j,unsigned type){
 uint8_t payload[300],ip[800];
 const size_t plen=dhcp_msg(payload,type,j->dhcp.xid,wifi_ip4(192,168,50,23),
  wifi_ip4(192,168,50,1),wifi_ip4(255,255,255,0),wifi_ip4(192,168,50,1),
  wifi_ip4(192,168,50,53),3600,j->sta);
 const int ilen=wifi_net_udp4_build(ip,sizeof ip,0x1234,wifi_ip4(192,168,50,1),
  0xffffffffu,67,68,payload,plen);
 assert(ilen>0);
 return rx_data(j,j->bssid,j->sta,0x0800,ip,(size_t)ilen,1);
}
static size_t dns_answer(uint8_t*out,size_t cap,uint16_t txid,const char*host,uint32_t ip){
 memset(out,0,cap);
 out[0]=(uint8_t)(txid>>8);out[1]=(uint8_t)txid;out[2]=0x81;out[3]=0x80;
 out[4]=0;out[5]=1;out[6]=0;out[7]=1;
 size_t at=12,n=0;
 while(host[n]){
  size_t s=n;
  while(host[n]&&host[n]!='.')n++;
  const size_t l=n-s;
  assert(l&&l<=63&&at+1+l<cap);
  out[at++]=(uint8_t)l;copy(out+at,(const uint8_t*)host+s,l);at+=l;
  if(host[n]=='.')n++;
 }
 out[at++]=0;
 out[at++]=0;out[at++]=1;out[at++]=0;out[at++]=1;
 out[at++]=0xc0;out[at++]=0x0c;
 out[at++]=0;out[at++]=1;out[at++]=0;out[at++]=1;
 out[at++]=0;out[at++]=0;out[at++]=0;out[at++]=60;
 out[at++]=0;out[at++]=4;
 out[at++]=(uint8_t)(ip>>24);out[at++]=(uint8_t)(ip>>16);
 out[at++]=(uint8_t)(ip>>8);out[at++]=(uint8_t)ip;
 return at;
}
static int rx_dns(struct iwl8265_join_transport*j){
 uint8_t dns[256],ip[512];
 const size_t dlen=dns_answer(dns,sizeof dns,j->dns.txid,"example.com",wifi_ip4(93,184,216,34));
 const int ilen=wifi_net_udp4_build(ip,sizeof ip,0x2345,j->dhcp.lease.dns[0],
  j->dhcp.lease.address,53,53000,dns,dlen);
 assert(ilen>0);
 return rx_data(j,j->bssid,j->sta,0x0800,ip,(size_t)ilen,1);
}
static int rx_icmp(struct iwl8265_join_transport*j){
 uint8_t ip[128];
 memset(ip,0,sizeof ip);
 const size_t ilen=8+8;
 const size_t total=20+ilen;
 ip[0]=0x45;ip[2]=(uint8_t)(total>>8);ip[3]=(uint8_t)total;
 w16be(ip+4,0x4040);w16be(ip+6,0x4000);ip[8]=64;ip[9]=1;
 ip[12]=(uint8_t)(j->dhcp.lease.gateway>>24);ip[13]=(uint8_t)(j->dhcp.lease.gateway>>16);
 ip[14]=(uint8_t)(j->dhcp.lease.gateway>>8);ip[15]=(uint8_t)j->dhcp.lease.gateway;
 ip[16]=(uint8_t)(j->dhcp.lease.address>>24);ip[17]=(uint8_t)(j->dhcp.lease.address>>16);
 ip[18]=(uint8_t)(j->dhcp.lease.address>>8);ip[19]=(uint8_t)j->dhcp.lease.address;
 w16be(ip+10,wifi_net_checksum(ip,20));
 uint8_t*ic=ip+20;
 ic[0]=0;ic[1]=0;w16be(ic+4,0x564f);w16be(ic+6,1);
 copy(ic+8,(const uint8_t*)"VORAMNIA",8);
 w16be(ic+2,wifi_net_checksum(ic,ilen));
 return rx_data(j,j->bssid,j->sta,0x0800,ip,total,1);
}
static void build(struct iwl8265_join_transport*j,uint8_t*out,size_t cap,
                  uint8_t want_op,unsigned want_len){
 uint8_t op=0,group=0;unsigned n=0;
 assert(iwl8265_join_build_command(j,out,cap,&op,&group,&n));
 assert(op==want_op&&group==0&&n==want_len);
}
static void ack(struct iwl8265_join_transport*j,const void*data,size_t n){
 assert(iwl8265_join_ack(j,j->op,j->group,data,n));
}
static void success_path(void){
 struct iwl8265_join_transport j;struct wifi_credentials c;
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&c);
 uint8_t out[256];
 /* MAC context: BSS station, queues 4/5, local STA and AP BSSID. */
 build(&j,out,sizeof out,0x28,148);
 assert(le32(out+4)==1&&le32(out+8)==5&&!memcmp(out+16,FIX_STA,6)&&!memcmp(out+24,FIX_BSSID,6));
 assert(le32(out+52)==0x46&&le32(out+100)==0&&le32(out+132)==10);
 ack(&j,0,0);assert(j.step==IWL_JOIN_PHY_CTX);
 /* PHY context: channel 6, both antenna chains. */
 build(&j,out,sizeof out,0x08,36);
 assert(out[16]==1&&out[17]==6&&le32(out+20)==((3u<<1)|(1u<<10)|(1u<<12))&&
        le32(out+24)==((3u<<1)|(1u<<10)|(1u<<12)));
 ack(&j,0,0);assert(j.step==IWL_JOIN_ADD_STA);
 /* ADD_STA: AP station, all TIDs enabled, queues 4 and 5. */
 build(&j,out,sizeof out,0x18,48);
 assert(out[0]==0&&out[16]==0&&!memcmp(out+8,FIX_BSSID,6)&&le32(out+40)==0x30&&out[46]==128);
 uint8_t status[4]={1,0,0,0};ack(&j,status,4);assert(j.step==IWL_JOIN_SCD_MGMT);
 /* Management queue 5, TID 8, FIFO 3. */
 build(&j,out,sizeof out,0x1d,12);
 assert(out[2]==8&&out[3]==5&&out[4]==1&&out[5]==0&&out[6]==3&&out[7]==64);
 uint8_t scd[4]={0,0,8,5};ack(&j,scd,4);assert(j.step==IWL_JOIN_AUTH_TX);
 /* Auth frame on queue 5. */
 struct iwl_join_tx tx;
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(tx.queue==5&&tx.tid==8&&tx.sec_ctl==0&&!tx.encrypted&&tx.frame_len==30);
 assert(le16(tx.frame)==0x00b0&&!memcmp(tx.frame+4,FIX_BSSID,6)&&!memcmp(tx.frame+10,FIX_STA,6));
 assert(j.step==IWL_JOIN_AUTH_WAIT);
 assert(rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==1&&j.step==IWL_JOIN_ASSOC_TX);
 /* Assoc frame on queue 5. */
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(tx.queue==5&&tx.tid==8&&tx.frame_len==71&&le16(tx.frame)==0x0000);
 assert(j.step==IWL_JOIN_ASSOC_WAIT);
 assert(rx_mgmt(&j,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP)==1&&j.step==IWL_JOIN_MAC_ASSOC);
 assert(j.assoc_id[0]==0x01&&j.assoc_id[1]==0xc0);
 /* MAC context modify with assoc id. */
 build(&j,out,sizeof out,0x28,148);
 assert(le32(out+4)==2&&le32(out+100)==1&&le32(out+136)==0xc001);
 ack(&j,0,0);assert(j.step==IWL_JOIN_EAPOL1_WAIT);
 /* EAPOL1 unencrypted data frame. */
 assert(rx_data(&j,FIX_BSSID,FIX_STA,0x888e,FIX_MSG1,sizeof FIX_MSG1,0)==1);
 assert(j.step==IWL_JOIN_EAPOL2_TX);
 /* EAPOL2 unencrypted data frame on queue 4. */
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(tx.queue==4&&tx.tid==0&&tx.sec_ctl==0&&!tx.encrypted);
 assert(tx.frame_len==32+sizeof FIX_MSG2&&(tx.frame[1]&0x40)==0);
 assert(!memcmp(tx.frame+32,FIX_MSG2,sizeof FIX_MSG2));
 assert(j.step==IWL_JOIN_EAPOL3_WAIT);
 assert(rx_data(&j,FIX_BSSID,FIX_STA,0x888e,FIX_MSG3,sizeof FIX_MSG3,0)==1);
 assert(j.step==IWL_JOIN_PTK_INSTALL);
 /* PTK install: TK = PTK[32..47], key id 0. */
 build(&j,out,sizeof out,0x17,76);
 assert(out[0]==0&&out[1]==0&&le16(out+2)==0x0002&&!memcmp(out+4,FIX_PTK+32,16));
 ack(&j,status,4);assert(j.step==IWL_JOIN_GTK_INSTALL);
 /* GTK install: multicast, key id 1, GTK bytes. */
 build(&j,out,sizeof out,0x17,76);
 assert(out[0]==0&&out[1]==1&&le16(out+2)==(0x0002|(1u<<8)|0x4000)&&!memcmp(out+4,FIX_GTK,16));
 ack(&j,status,4);assert(j.step==IWL_JOIN_EAPOL4_TX);
 /* EAPOL4 protected frame on queue 4. */
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(tx.queue==4&&tx.tid==0&&tx.sec_ctl==0x12&&tx.encrypted);
 assert(tx.frame_len==32+sizeof FIX_MSG4+16&&(tx.frame[1]&0x40));
 assert(!memcmp(tx.frame+32,FIX_MSG4,sizeof FIX_MSG4));
 assert(j.step==IWL_JOIN_SCD_DATA);
 /* Data queue 4, TID 0, FIFO 1, aggregate. */
 build(&j,out,sizeof out,0x1d,12);
 assert(out[2]==0&&out[3]==4&&out[4]==1&&out[5]==1&&out[6]==1&&out[7]==64);
 uint8_t scd_data[4]={0,0,0,4};ack(&j,scd_data,4);assert(j.step==IWL_JOIN_DHCP_TX);
 /* DHCP discover -> offer -> request -> ack. */
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(tx.queue==4&&tx.encrypted&&tx.sec_ctl==0x12);
 assert(j.step==IWL_JOIN_DHCP_WAIT);
 assert(rx_dhcp(&j,2)==1&&j.step==IWL_JOIN_DHCP_TX);
 assert(iwl8265_join_next_tx(&j,&tx)&&j.step==IWL_JOIN_DHCP_WAIT);
 assert(rx_dhcp(&j,5)==1&&j.step==IWL_JOIN_DNS_TX);
 assert(j.dhcp.lease.address==wifi_ip4(192,168,50,23));
 /* DNS query -> answer -> ICMP. */
 assert(iwl8265_join_next_tx(&j,&tx)&&j.step==IWL_JOIN_DNS_WAIT);
 assert(rx_dns(&j)==1&&j.step==IWL_JOIN_ICMP_TX);
 assert(j.dns.address==wifi_ip4(93,184,216,34));
 /* ICMP echo -> reply -> complete. */
 assert(iwl8265_join_next_tx(&j,&tx)&&j.step==IWL_JOIN_ICMP_WAIT);
 assert(rx_icmp(&j)==1&&j.step==IWL_JOIN_DONE);
 assert(!iwl8265_join_next_tx(&j,&tx));
 iwl8265_join_wipe(&j);all_zero(&j,sizeof j);
 wifi_credentials_destroy(&c);
 puts("PASS: active join command encoding, queue/TID, PTK/GTK, CCMP data and DHCP/DNS/ICMP handoff");
}
static void failure_paths(void){
 struct iwl8265_join_transport j;struct wifi_credentials c;
 uint8_t out[256],op=0,group=0;unsigned n=0;
 /* Wrong passphrase: msg3 MIC fails and keys are wiped. */
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_WRONG_PASS,sizeof FIX_WRONG_PASS,&c);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));
 uint8_t status[4]={1,0,0,0};ack(&j,status,4);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));
 uint8_t scd[4]={0,0,8,5};ack(&j,scd,4);
 struct iwl_join_tx tx;
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(rx_mgmt(&j,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP)==1);
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(rx_mgmt(&j,FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP)==1);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(rx_data(&j,FIX_BSSID,FIX_STA,0x888e,FIX_MSG1,sizeof FIX_MSG1,0)==1);
 assert(iwl8265_join_next_tx(&j,&tx));
 assert(rx_data(&j,FIX_BSSID,FIX_STA,0x888e,FIX_MSG3,sizeof FIX_MSG3,0)<0);
 assert(j.step==IWL_JOIN_FAILED&&j.error==IWL_JOIN_ERR_BAD_MIC);
 all_zero(j.join.ptk,sizeof j.join.ptk);all_zero(j.join.pmk,sizeof j.join.pmk);
 assert(!iwl8265_join_next_tx(&j,&tx));
 iwl8265_join_wipe(&j);wifi_credentials_destroy(&c);
 /* Auth rejection. */
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&c);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,status,4);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,scd,4);
 assert(iwl8265_join_next_tx(&j,&tx));
 uint8_t reject[sizeof FIX_AUTH_RESP];copy(reject,FIX_AUTH_RESP,sizeof reject);reject[28]=1;
 assert(rx_mgmt(&j,reject,sizeof reject)<0);
 assert(j.step==IWL_JOIN_FAILED&&j.error==IWL_JOIN_ERR_REJECTED);
 iwl8265_join_wipe(&j);wifi_credentials_destroy(&c);
 /* ADD_STA firmware refusal. */
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&c);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));ack(&j,0,0);
 assert(iwl8265_join_build_command(&j,out,sizeof out,&op,&group,&n));
 uint8_t refuse[4]={0,0,0,0};
 assert(!iwl8265_join_ack(&j,j.op,j.group,refuse,4));
 assert(j.step==IWL_JOIN_FAILED&&j.error==IWL_JOIN_ERR_REJECTED);
 iwl8265_join_wipe(&j);wifi_credentials_destroy(&c);
 /* Timeout retries auth four times, then fails. */
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&c);
 j.step=IWL_JOIN_AUTH_TX;
 for(int i=0;i<4;i++){
  assert(iwl8265_join_next_tx(&j,&tx)&&j.step==IWL_JOIN_AUTH_WAIT);
  assert(iwl8265_join_timeout(&j)==1&&j.step==IWL_JOIN_AUTH_TX);
 }
 assert(iwl8265_join_next_tx(&j,&tx)&&j.step==IWL_JOIN_AUTH_WAIT);
 assert(iwl8265_join_timeout(&j)==0&&j.step==IWL_JOIN_FAILED&&j.error==IWL_JOIN_ERR_TIMEOUT);
 iwl8265_join_wipe(&j);wifi_credentials_destroy(&c);
 puts("PASS: wrong key, auth rejection, ADD_STA refusal and bounded timeout unwind");
}

/* Minimal register model for the join ring/FIFO bind, TX and close path. */
enum { SCD_REG=0xa02c00, SCD_SRAM=0xa02c00, SCD_DRAM=0xa02c08, SCD_FACT=0xa02c10,
       SCD_ACTIVE=0xa02c14, SCD_WR0=0xa02c18, SCD_RD0=0xa02c68, SCD_STATUS0=0xa02d0c,
       SCD_ENABLE=0xa02e54, TX_BASE0=0x19d0, TX_BASE4=0x19e0, TX_BASE5=0x19e4,
       TX_DMA1=0x1d20, TX_DMA3=0x1d60, TX_DMA7=0x1de0, TX_IDLE=0x1eb0, TX_KICK=0x460,
       TX_ON=0x80000008u, Q0_ACTIVE=0x1fu };
static _Alignas(4096) uint8_t stage[IWL8265_CHUNK_MAX],arena[IWL_CMD_RT_BYTES];
static _Alignas(4096) uint8_t rxmem[IWL_INIT_RX_BYTES],bc[IWL_CMD_BC_BYTES];
#define ARENA_BUS UINT64_C(0xe20000000)
#define RX_BUS UINT64_C(0xe30000000)
#define BC_BUS UINT64_C(0xe40000000)
#define STAGE_BUS UINT64_C(0xe50000000)
static struct fake {
 uint32_t mmio[8192/4],prph[0x400/4],sram[IWL_CMD_SCD_END/4];
 unsigned held,good,kicks,stop_waits;
} f;
static int guard(void*ctx,uint64_t epoch){assert(ctx==&f);return f.good&&epoch==819;}
static int hold(void*ctx,uint64_t epoch){assert(guard(ctx,epoch)&&!f.held);f.held=1;return 1;}
static int release(void*ctx){assert(ctx==&f&&f.good&&f.held);f.held=0;return 1;}
static int sync(void*ctx,enum iwl_cmd_sync d){assert(ctx==&f&&f.good);(void)d;return 1;}
static int delay(void*ctx,unsigned us){assert(ctx==&f&&f.held&&us==10);f.stop_waits++;return 1;}
static int contain(void*ctx,uint64_t epoch){assert(ctx==&f&&epoch==819);f.good=0;return 1;}
static int read_reg(void*ctx,enum iwl_cmd_space s,uint32_t a,uint32_t*v){
 assert(ctx==&f&&f.held&&f.good&&!(a&3u));
 if(s==IWL_CMD_MMIO){
  assert(a<sizeof f.mmio);
  if(a==TX_IDLE){
   const int idle=!f.mmio[TX_DMA1/4]&&!f.mmio[TX_DMA3/4]&&!f.mmio[TX_DMA7/4];
   *v=idle?0x8a8a0000u:0;return 1;
  }
  *v=f.mmio[a/4];return 1;
 }
 if(s==IWL_CMD_PRPH){assert(a>=SCD_REG&&a-SCD_REG<sizeof f.prph);*v=f.prph[(a-SCD_REG)/4];return 1;}
 assert(s==IWL_CMD_SRAM&&a>=0x804000&&a-0x804000<sizeof f.sram);
 *v=f.sram[(a-0x804000)/4];return 1;
}
static int write_reg(void*ctx,enum iwl_cmd_space s,uint32_t a,uint32_t v){
 assert(ctx==&f&&f.held&&f.good&&!(a&3u));
 if(s==IWL_CMD_MMIO){
  assert(a<sizeof f.mmio);
  if(a==TX_KICK){
   if(v<=64)f.prph[(SCD_WR0-SCD_REG)/4]=v;
   else{
    const unsigned q=v>>8;
    assert(q==4||q==5);
    f.prph[((q==4?0xa02c28:0xa02c2c)-SCD_REG)/4]=(v&0xffu)+1u;
   }
   f.kicks++;
  }
  f.mmio[a/4]=v;return 1;
 }
 if(s==IWL_CMD_PRPH){assert(a>=SCD_REG&&a-SCD_REG<sizeof f.prph);f.prph[(a-SCD_REG)/4]=v;return 1;}
 assert(s==IWL_CMD_SRAM&&a>=0x804000&&a-0x804000<sizeof f.sram);
 f.sram[(a-0x804000)/4]=v;return 1;
}
static const struct iwl8265_cmd_hw_io io={&f,guard,hold,release,read_reg,write_reg,sync,delay,contain};
static void hardware_path(void){
 struct iwl8265_join_transport j;struct wifi_credentials c;
 memset(&j,0,sizeof j);begin(&j,(const char*)FIX_PASS,sizeof FIX_PASS,&c);
 memset(&f,0,sizeof f);f.good=1;
 memset(stage,0xa5,sizeof stage);memset(arena,0,sizeof arena);memset(rxmem,0,sizeof rxmem);memset(bc,0,sizeof bc);
 struct iwl8265_command cmd={0};
 cmd.state=IWL_CMD_DONE;cmd.arena=arena;cmd.arena_bytes=sizeof arena;cmd.bus=ARENA_BUS;
 cmd.scheduler_sram=0x804000;cmd.ring_base_units=(uint32_t)(ARENA_BUS>>8);cmd.producer=0;
 struct iwl8265_init_rx rx={0};
 rx.memory=rxmem;rx.bus=RX_BUS;rx.posted=32;rx.next=8;rx.staged=32;rx.valid=1;
 struct iwl8265_cmd_hw q={0};
 q.io=&io;q.rx=&rx;q.cmd=&cmd;q.epoch=819;q.bc_bus=BC_BUS;q.phase=IWL_CMD_HW_ACTIVE;
 f.prph[(SCD_SRAM-SCD_REG)/4]=0x804000;
 f.prph[(SCD_DRAM-SCD_REG)/4]=(uint32_t)(BC_BUS>>10);
 f.prph[(SCD_FACT-SCD_REG)/4]=0x80;
 f.prph[(SCD_ENABLE-SCD_REG)/4]=1;
 f.prph[(SCD_STATUS0-SCD_REG)/4]=Q0_ACTIVE;
 f.mmio[TX_BASE0/4]=(uint32_t)(ARENA_BUS>>8);
 f.mmio[TX_DMA7/4]=TX_ON;
 assert(!iwl8265_cmd_hw_join_bind(&q,&j,stage,sizeof stage-1,STAGE_BUS));
 assert(iwl8265_cmd_hw_join_bind(&q,&j,stage,sizeof stage,STAGE_BUS));
 assert(q.join_ready&&q.join_ring[0]==stage&&q.join_ring[1]==stage+IWL_JOIN_RING_BYTES);
 assert(q.join_frames==stage+IWL_JOIN_RING_TOTAL);
 assert(f.mmio[TX_BASE4/4]==(uint32_t)(STAGE_BUS>>8));
 assert(f.mmio[TX_BASE5/4]==(uint32_t)((STAGE_BUS+IWL_JOIN_RING_BYTES)>>8));
 assert(f.mmio[TX_DMA1/4]==TX_ON&&f.mmio[TX_DMA3/4]==TX_ON);
 cmd.state=IWL_CMD_IDLE;
 j.step=IWL_JOIN_AUTH_TX;
 assert(iwl8265_cmd_hw_join_tx(&q));
 assert(q.cmd->state==IWL_CMD_CAL_WAIT&&q.join_tx_count==1&&q.join_wr[1]==1&&f.kicks==1);
 const uint8_t*tfd=q.join_ring[1];
 assert(tfd[3]==1&&(le16(tfd+8)>>4)==86);
 const uint8_t*frame=q.join_frames;
 assert(le16(frame)==30&&le32(frame+4)==((1u<<3)|(1u<<13)));
 assert(frame[16]==0&&frame[17]==0&&frame[51]==8);
 assert(le16(frame+56)==0x00b0&&!memcmp(frame+56+4,FIX_BSSID,6));
 assert(iwl8265_cmd_hw_close(&q));
 assert(q.phase==IWL_CMD_HW_QUIET&&!f.mmio[TX_DMA1/4]&&!f.mmio[TX_DMA3/4]&&!f.mmio[TX_DMA7/4]);
 assert(!f.held&&f.good);
 iwl8265_join_wipe(&j);wifi_credentials_destroy(&c);
 puts("PASS: join ring bind, queue 5 TFD/TX_CMD write, FIFO 1/3 enable and verified close");
}
int main(void){
 success_path();
 failure_paths();
 hardware_path();
 return 0;
}
