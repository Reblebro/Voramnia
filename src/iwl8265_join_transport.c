#include "iwl8265_join_transport.h"
#include "iwl8265_rx.h"
#include "wifi_crypto.h"

enum { RX_MPDU=0xc1, MPDU_PREAMBLE=4, MPDU_STATUS=4,
       TX_CMD_SEC_CCM=0x02, TX_CMD_SEC_KEY_FROM_TABLE=0x10,
       STA_KEY_FLG_CCM=0x0002, STA_KEY_MULTICAST=0x4000,
       MAC_CTX_BYTES=148, PHY_CTX_BYTES=36, ADD_STA_BYTES=48,
       SCD_BYTES=12, STA_KEY_BYTES=76 };
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static void u16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void u32(uint8_t*p,uint32_t v){u16(p,v&65535u);u16(p+2,v>>16);}
static void copy(uint8_t*d,const uint8_t*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}
static void fail(struct iwl8265_join_transport*j,enum iwl_join_error e){
 if(j->step!=IWL_JOIN_FAILED)j->failed_step=(uint8_t)j->step;
 j->step=IWL_JOIN_FAILED;j->error=(uint8_t)e;j->pending=0;
 wifi_join_wipe(&j->join);
}
enum iwl_join_step iwl8265_join_reported_stage(const struct iwl8265_join_transport*j){
 if(!j)return IWL_JOIN_FAILED;
 return j->step==IWL_JOIN_FAILED?(enum iwl_join_step)j->failed_step:j->step;
}
static enum iwl_join_error map_join(enum wifi_join_error e){
 switch(e){
 case WIFI_JOIN_REJECTED:return IWL_JOIN_ERR_REJECTED;
 case WIFI_JOIN_TIMEOUT:return IWL_JOIN_ERR_TIMEOUT;
 case WIFI_JOIN_BAD_MIC:return IWL_JOIN_ERR_BAD_MIC;
 case WIFI_JOIN_WRONG_SECURITY:return IWL_JOIN_ERR_WRONG_SECURITY;
 case WIFI_JOIN_REPLAY:return IWL_JOIN_ERR_REPLAY;
 case WIFI_JOIN_BAD_FRAME:return IWL_JOIN_ERR_BAD_FRAME;
 case WIFI_JOIN_BAD_PARAM:return IWL_JOIN_ERR_BAD_PARAM;
 case WIFI_JOIN_STATE:return IWL_JOIN_ERR_STATE;
 default:return IWL_JOIN_ERR_NONE;
 }
}
void iwl8265_join_wipe(struct iwl8265_join_transport*j){
 if(j){volatile uint8_t*p=(volatile uint8_t*)j;for(size_t i=0;i<sizeof(*j);i++)p[i]=0;}
}
int iwl8265_join_begin(struct iwl8265_join_transport*j,const struct wifi_credentials*c,
 const uint8_t bssid[6],uint8_t channel,const uint8_t sta[6],const uint8_t snonce[32],
 uint8_t tx_ant,uint8_t rx_ant,uint64_t epoch){
 if(!j||j->step||!c||!bssid||!sta||!snonce||!epoch||!channel||channel>14||
    !tx_ant||!rx_ant||(tx_ant&~7u)||(rx_ant&~7u))return 0;
 if(!wifi_join_begin(&j->join,c,bssid,sta,channel,snonce))return 0;
 copy(j->bssid,bssid,6);copy(j->sta,sta,6);
 j->channel=channel;j->tx_ant=tx_ant;j->rx_ant=rx_ant;j->epoch=epoch;
 j->step=IWL_JOIN_MAC_CTX;j->error=IWL_JOIN_ERR_NONE;
 return 1;
}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
static uint8_t update_stage_value(const struct wifi_update*u){
 if(u->status==WU_STAGED||u->status==WU_VERIFY_REFUSED||u->status==WU_STORE_ERROR)
  return u->su_status;
 return u->stage;
}
static void update_failed(struct iwl8265_join_transport*j,uint8_t status,uint8_t stage){
 j->update_status=status;j->update_stage=stage;
 j->step=IWL_JOIN_DONE;j->error=IWL_JOIN_ERR_NONE;j->pending=0;
}
int iwl8265_join_set_update(struct iwl8265_join_transport*j,const struct wifi_update_request*req){
 if(!j||!req||!req->url||!req->payload||!req->payload_cap||!req->stage)return 0;
 j->update_request=*req;j->update_enabled=1;
 uint8_t status=WU_BAD_URL;
 if(!wifi_update_parse_url(req->url,&j->update.url,&status)){
  j->update_status=status;j->update_stage=WU_STAGE_URL;
  return 1;
 }
 j->update_status=WU_FETCHING;j->update_stage=WU_STAGE_URL;
 return 1;
}
#endif
int iwl8265_join_command_ready(const struct iwl8265_join_transport*j){
 if(!j)return 0;
 switch(j->step){
 case IWL_JOIN_MAC_CTX:case IWL_JOIN_PHY_CTX:case IWL_JOIN_ADD_STA:
 case IWL_JOIN_SCD_MGMT:case IWL_JOIN_MAC_ASSOC:case IWL_JOIN_PTK_INSTALL:
 case IWL_JOIN_GTK_INSTALL:case IWL_JOIN_SCD_DATA:return !j->pending;
 default:return 0;
 }
}
int iwl8265_join_tx_ready(const struct iwl8265_join_transport*j){
 if(!j)return 0;
 switch(j->step){
 case IWL_JOIN_AUTH_TX:case IWL_JOIN_ASSOC_TX:case IWL_JOIN_EAPOL2_TX:
 case IWL_JOIN_EAPOL4_TX:case IWL_JOIN_DHCP_TX:case IWL_JOIN_DNS_TX:
 case IWL_JOIN_ICMP_TX:
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_TX:case IWL_JOIN_UPDATE_TCP_TX:
#endif
  return 1;
 default:return 0;
 }
}
int iwl8265_join_waiting(const struct iwl8265_join_transport*j){
 if(!j)return 0;
 switch(j->step){
 case IWL_JOIN_AUTH_WAIT:case IWL_JOIN_ASSOC_WAIT:case IWL_JOIN_EAPOL1_WAIT:
 case IWL_JOIN_EAPOL3_WAIT:case IWL_JOIN_DHCP_WAIT:case IWL_JOIN_DNS_WAIT:
 case IWL_JOIN_ICMP_WAIT:
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_WAIT:case IWL_JOIN_UPDATE_TCP_WAIT:
#endif
  return 1;
 default:return 0;
 }
}
static unsigned mac_context(const struct iwl8265_join_transport*j,uint8_t*p,int assoc){
 for(unsigned i=0;i<MAC_CTX_BYTES;i++)p[i]=0;
 u32(p+0,0); /* id_and_color */
 u32(p+4,assoc?2u:1u); /* ADD or MODIFY */
 u32(p+8,5); /* BSS_STA */
 u32(p+12,0); /* tsf_id */
 copy(p+16,j->sta,6);
 copy(p+24,j->bssid,6);
 u32(p+32,0x0000000f); /* basic CCK rates */
 u32(p+36,0x0000fff0); /* basic OFDM rates */
 u32(p+40,0); /* protection_flags */
 u32(p+44,0); /* cck_short_preamble */
 u32(p+48,0x10); /* short_slot */
 u32(p+52,0x46); /* control/mgmt + accept group + in beacon */
 u32(p+56,0); /* qos_flags */
 for(unsigned i=0;i<5;i++){
  uint8_t*a=p+60+8*i;
  u16(a+0,0x0f);u16(a+2,0x3f);a[4]=1;a[5]=(uint8_t)(i<4?(1u<<i):0);u16(a+6,0);
 }
 u32(p+100,assoc?1u:0u); /* is_assoc */
 u32(p+132,10); /* listen_interval */
 u32(p+136,assoc?(uint32_t)le16(j->assoc_id):0u);
 return MAC_CTX_BYTES;
}
static unsigned phy_context(const struct iwl8265_join_transport*j,uint8_t*p){
 for(unsigned i=0;i<PHY_CTX_BYTES;i++)p[i]=0;
 u32(p+0,0); /* id_and_color */
 u32(p+4,1); /* ADD */
 p[16]=1; /* 2.4 GHz */
 p[17]=j->channel;
 u32(p+20,(uint32_t)((j->tx_ant<<1)|(1u<<10)|(1u<<12)));
 u32(p+24,(uint32_t)((j->rx_ant<<1)|(1u<<10)|(1u<<12)));
 return PHY_CTX_BYTES;
}
static unsigned add_sta(const struct iwl8265_join_transport*j,uint8_t*p){
 for(unsigned i=0;i<ADD_STA_BYTES;i++)p[i]=0;
 p[0]=0; /* ADD */
 p[1]=0; /* awake_acs */
 u16(p+2,0); /* tid_disable_tx */
 u32(p+4,0); /* mac_id_n_color */
 copy(p+8,j->bssid,6);
 p[16]=0; /* sta_id */
 p[17]=0; /* modify_mask */
 u32(p+20,0); /* station_flags */
 u32(p+24,0); /* station_flags_msk */
 p[28]=0;p[29]=0;u16(p+30,0);
 u16(p+32,0);p[34]=0;p[35]=0; /* station_type LINK */
 u16(p+36,0);u16(p+38,0);
 u32(p+40,0x30); /* queues 4 and 5 */
 u16(p+44,0);p[46]=128;p[47]=0;
 return ADD_STA_BYTES;
}
static unsigned scd_queue(uint8_t*p,unsigned tid,unsigned queue,unsigned aggregate,unsigned fifo){
 for(unsigned i=0;i<SCD_BYTES;i++)p[i]=0;
 p[0]=0; /* token */
 p[1]=0; /* sta_id */
 p[2]=(uint8_t)tid;
 p[3]=(uint8_t)queue;
 p[4]=1; /* enable */
 p[5]=(uint8_t)aggregate;
 p[6]=(uint8_t)fifo;
 p[7]=64; /* window */
 return SCD_BYTES;
}
static unsigned sta_key(const struct iwl8265_join_transport*j,uint8_t*p,int gtk){
 if(gtk&&j->join.gtk_len!=16)return 0;
 for(unsigned i=0;i<STA_KEY_BYTES;i++)p[i]=0;
 p[0]=0; /* sta_id */
 p[1]=(uint8_t)(gtk?1:0); /* key_offset */
 const unsigned key_id=gtk?(j->join.gtk_key_id&3u):0;
 const unsigned flags=STA_KEY_FLG_CCM|(key_id<<8)|(gtk?STA_KEY_MULTICAST:0);
 u16(p+2,flags);
 if(gtk)copy(p+4,j->join.gtk,16);
 else copy(p+4,j->join.ptk+32,16);
 return STA_KEY_BYTES;
}
int iwl8265_join_build_command(struct iwl8265_join_transport*j,uint8_t*out,size_t cap,
 uint8_t*op,uint8_t*group,unsigned*length){
 if(!j||!out||!op||!group||!length||j->pending||!iwl8265_join_command_ready(j))return 0;
 unsigned n=0,cmd=0;
 switch(j->step){
 case IWL_JOIN_MAC_CTX:cmd=0x28;n=mac_context(j,out,0);break;
 case IWL_JOIN_PHY_CTX:cmd=0x08;n=phy_context(j,out);break;
 case IWL_JOIN_ADD_STA:cmd=0x18;n=add_sta(j,out);break;
 case IWL_JOIN_SCD_MGMT:cmd=0x1d;n=scd_queue(out,8,5,0,3);break;
 case IWL_JOIN_MAC_ASSOC:cmd=0x28;n=mac_context(j,out,1);break;
 case IWL_JOIN_PTK_INSTALL:cmd=0x17;n=sta_key(j,out,0);break;
 case IWL_JOIN_GTK_INSTALL:cmd=0x17;n=sta_key(j,out,1);break;
 case IWL_JOIN_SCD_DATA:cmd=0x1d;n=scd_queue(out,0,4,1,1);break;
 default:return 0;
 }
 if(!n||n>cap)return 0;
 *op=(uint8_t)cmd;*group=0;*length=n;
 j->op=(uint8_t)cmd;j->group=0;j->pending=1;
 return 1;
}
int iwl8265_join_ack(struct iwl8265_join_transport*j,unsigned op,unsigned group,const void*data,size_t n){
 if(!j||!j->pending||j->step==IWL_JOIN_FAILED||j->step==IWL_JOIN_DONE)return 0;
 if(op!=j->op||group!=j->group){fail(j,IWL_JOIN_ERR_REJECTED);return 0;}
 const uint8_t*p=data;
 int ok=0;
 switch(j->step){
 case IWL_JOIN_MAC_CTX:
 case IWL_JOIN_PHY_CTX:
 case IWL_JOIN_MAC_ASSOC:
  ok=(n==0);break;
 case IWL_JOIN_ADD_STA:
 case IWL_JOIN_PTK_INSTALL:
 case IWL_JOIN_GTK_INSTALL:
  ok=(n==4&&p&&(le32(p)&0xffu)==1);break;
 case IWL_JOIN_SCD_MGMT:
  ok=(n==4&&p&&p[0]==0&&p[1]==0&&p[2]==8&&p[3]==5);break;
 case IWL_JOIN_SCD_DATA:
  ok=(n==4&&p&&p[0]==0&&p[1]==0&&p[2]==0&&p[3]==4);break;
 default:ok=0;break;
 }
 if(!ok){fail(j,IWL_JOIN_ERR_REJECTED);return 0;}
 j->pending=0;
 switch(j->step){
 case IWL_JOIN_MAC_CTX:j->step=IWL_JOIN_PHY_CTX;break;
 case IWL_JOIN_PHY_CTX:j->step=IWL_JOIN_ADD_STA;break;
 case IWL_JOIN_ADD_STA:j->step=IWL_JOIN_SCD_MGMT;break;
 case IWL_JOIN_SCD_MGMT:j->step=IWL_JOIN_AUTH_TX;break;
 case IWL_JOIN_MAC_ASSOC:j->step=IWL_JOIN_EAPOL1_WAIT;break;
 case IWL_JOIN_PTK_INSTALL:j->step=IWL_JOIN_GTK_INSTALL;break;
 case IWL_JOIN_GTK_INSTALL:j->step=IWL_JOIN_EAPOL4_TX;break;
 case IWL_JOIN_SCD_DATA:
  wifi_dhcp_start(&j->dhcp,j->sta,(0x564f5241u^(uint32_t)j->join.snonce[0])|
   ((uint32_t)j->join.snonce[1]<<8)|((uint32_t)j->join.snonce[2]<<16)|
   ((uint32_t)j->join.snonce[3]<<24));
  if(j->dhcp.phase==WIFI_DHCP_FAILED){fail(j,IWL_JOIN_ERR_BAD_PARAM);return 0;}
  j->step=IWL_JOIN_DHCP_TX;break;
 default:break;
 }
 return 1;
}
static int encrypted_wrap(struct iwl_join_tx*tx,const uint8_t*bssid,const uint8_t*sta,
 uint16_t ethertype,const void*payload,size_t len){
 const int n=wifi_dot11_wrap(tx->frame,sizeof tx->frame,bssid,sta,0,ethertype,payload,len);
 if(n<=0||(size_t)n+16>sizeof tx->frame)return 0;
 tx->frame[1]|=0x40; /* Protected bit; firmware supplies IV and MIC. */
 for(unsigned i=0;i<16;i++)tx->frame[n+i]=0;
 tx->frame_len=(size_t)n+16;
 tx->queue=4;tx->tid=0;tx->sec_ctl=TX_CMD_SEC_CCM|TX_CMD_SEC_KEY_FROM_TABLE;
 tx->encrypted=1;
 return 1;
}
int iwl8265_join_next_tx(struct iwl8265_join_transport*j,struct iwl_join_tx*tx){
 if(!j||!tx||!iwl8265_join_tx_ready(j))return 0;
 for(size_t i=0;i<sizeof(*tx);i++)((uint8_t*)tx)[i]=0;
 uint8_t tmp[512];
 int n=0;
 switch(j->step){
 case IWL_JOIN_AUTH_TX:
  n=wifi_join_next(&j->join,tx->frame,sizeof tx->frame);
  if(n<=0)goto bad;
  tx->frame_len=(size_t)n;tx->queue=5;tx->tid=8;tx->sec_ctl=0;tx->encrypted=0;
  j->step=IWL_JOIN_AUTH_WAIT;break;
 case IWL_JOIN_ASSOC_TX:
  n=wifi_join_next(&j->join,tx->frame,sizeof tx->frame);
  if(n<=0)goto bad;
  tx->frame_len=(size_t)n;tx->queue=5;tx->tid=8;tx->sec_ctl=0;tx->encrypted=0;
  j->step=IWL_JOIN_ASSOC_WAIT;break;
 case IWL_JOIN_EAPOL2_TX:
  n=wifi_join_next(&j->join,tmp,sizeof tmp);
  if(n<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x888e,tmp,(size_t)n))goto bad;
  tx->encrypted=0;tx->sec_ctl=0; /* EAPOL-Key msg2 is not CCMP protected. */
  tx->frame[1]&=~0x40;tx->frame_len=(size_t)n+32;
  j->step=IWL_JOIN_EAPOL3_WAIT;break;
 case IWL_JOIN_EAPOL4_TX:
  n=wifi_join_next(&j->join,tmp,sizeof tmp);
  if(n<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x888e,tmp,(size_t)n))goto bad;
  j->step=IWL_JOIN_SCD_DATA;break;
 case IWL_JOIN_DHCP_TX: {
  n=wifi_dhcp_next(&j->dhcp,tmp,sizeof tmp);
  if(n<=0)goto bad;
  uint8_t ip[768];
  const int ilen=wifi_net_udp4_build(ip,sizeof ip,(uint16_t)(0x1000+j->tx_count),
   0,0xffffffffu,68,67,tmp,(size_t)n);
  if(ilen<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x0800,ip,(size_t)ilen))goto bad;
  j->step=IWL_JOIN_DHCP_WAIT;break;
 }
 case IWL_JOIN_DNS_TX: {
  n=wifi_dns_next(&j->dns,tmp,sizeof tmp);
  if(n<=0)goto bad;
  uint8_t ip[768];
  const int ilen=wifi_net_udp4_build(ip,sizeof ip,(uint16_t)(0x2000+j->tx_count),
   j->dhcp.lease.address,j->dhcp.lease.dns[0],53000,53,tmp,(size_t)n);
  if(ilen<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x0800,ip,(size_t)ilen))goto bad;
  j->step=IWL_JOIN_DNS_WAIT;break;
 }
 case IWL_JOIN_ICMP_TX: {
  n=wifi_icmp_build(&j->icmp,tmp,sizeof tmp);
  if(n<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x0800,tmp,(size_t)n))goto bad;
  j->step=IWL_JOIN_ICMP_WAIT;break;
 }
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_TX: {
  n=wifi_dns_next(&j->update_dns,tmp,sizeof tmp);
  if(n<=0)goto bad;
  uint8_t ip[768];
  const int ilen=wifi_net_udp4_build(ip,sizeof ip,(uint16_t)(0x3000+j->tx_count),
   j->dhcp.lease.address,j->dhcp.lease.dns[0],53001,53,tmp,(size_t)n);
  if(ilen<=0||!encrypted_wrap(tx,j->bssid,j->sta,0x0800,ip,(size_t)ilen))goto bad;
  j->step=IWL_JOIN_UPDATE_DNS_WAIT;break;
 }
 case IWL_JOIN_UPDATE_TCP_TX: {
  uint8_t ip[1500];size_t ilen=0;
  if(!wifi_update_next_tx(&j->update,ip,sizeof ip,&ilen)){
   update_failed(j,j->update.status,update_stage_value(&j->update));
   return 0;
  }
  if(!encrypted_wrap(tx,j->bssid,j->sta,0x0800,ip,ilen))goto bad;
  if(wifi_update_has_tx(&j->update))j->step=IWL_JOIN_UPDATE_TCP_TX;
  else if(wifi_update_done(&j->update)){
   j->update_status=j->update.status;j->update_stage=update_stage_value(&j->update);
   j->step=IWL_JOIN_DONE;
  }else j->step=IWL_JOIN_UPDATE_TCP_WAIT;
  break;
 }
#endif
 default:return 0;
 }
 j->tx_count++;
 return 1;
bad:
 fail(j,IWL_JOIN_ERR_BAD_PARAM);return 0;
}
static int mgmt_rx(struct iwl8265_join_transport*j,const uint8_t*f,size_t len){
 if(len<30)return 0;
 const unsigned fc=le16(f);
 if(j->step==IWL_JOIN_AUTH_WAIT&&fc==0x00b0){
  if(!wifi_equal(f+4,j->sta,6)||!wifi_equal(f+10,j->bssid,6)||!wifi_equal(f+16,j->bssid,6))return 0;
  const enum wifi_join_error e=wifi_join_rx_mgmt(&j->join,f,len);
  if(e!=WIFI_JOIN_OK){fail(j,map_join(e));return -1;}
  j->step=IWL_JOIN_ASSOC_TX;return 1;
 }
 if(j->step==IWL_JOIN_ASSOC_WAIT&&fc==0x0010){
  if(!wifi_equal(f+4,j->sta,6)||!wifi_equal(f+10,j->bssid,6)||!wifi_equal(f+16,j->bssid,6))return 0;
  const enum wifi_join_error e=wifi_join_rx_mgmt(&j->join,f,len);
  if(e!=WIFI_JOIN_OK){fail(j,map_join(e));return -1;}
  j->assoc_id[0]=f[28];j->assoc_id[1]=f[29];
  j->step=IWL_JOIN_MAC_ASSOC;return 1;
 }
 return 0;
}
static int eapol_rx(struct iwl8265_join_transport*j,const uint8_t*payload,size_t len){
 if(j->step!=IWL_JOIN_EAPOL1_WAIT&&j->step!=IWL_JOIN_EAPOL3_WAIT)return 0;
 const enum wifi_join_error e=wifi_join_rx_eapol(&j->join,payload,len);
 if(e!=WIFI_JOIN_OK){fail(j,map_join(e));return -1;}
 if(j->step==IWL_JOIN_EAPOL1_WAIT)j->step=IWL_JOIN_EAPOL2_TX;
 else j->step=IWL_JOIN_PTK_INSTALL;
 return 1;
}
static int ipv4_rx(struct iwl8265_join_transport*j,const uint8_t*payload,size_t len){
 if(j->step==IWL_JOIN_ICMP_WAIT){
  const enum wifi_icmp_error e=wifi_icmp_rx(&j->icmp,payload,len);
  if(e!=WIFI_ICMP_OK){fail(j,e==WIFI_ICMP_TIMEOUT?IWL_JOIN_ERR_TIMEOUT:IWL_JOIN_ERR_BAD_FRAME);return -1;}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  if(j->update_enabled){
   if(j->update_status==WU_BAD_URL||j->update_status==WU_HTTPS_UNSUPPORTED){
    j->step=IWL_JOIN_DONE;return 1;
   }
   j->update_request.local_ip=j->dhcp.lease.address;
   struct wifi_update_url update_url=j->update.url; /* begin() zeroes j->update */
   wifi_update_begin(&j->update,&update_url,&j->update_request);
   if(j->update.status!=WU_FETCHING){
    j->update_status=j->update.status;j->update_stage=update_stage_value(&j->update);
    j->step=IWL_JOIN_DONE;return 1;
   }
   if(j->update.has_ip){j->step=IWL_JOIN_UPDATE_TCP_TX;return 1;}
   const uint16_t txid=(uint16_t)(0x1300u|(j->join.frames_sent&0xffu));
   wifi_dns_start(&j->update_dns,j->update.url.host,txid?txid:0x1301);
   if(j->update_dns.phase==WIFI_DNS_FAILED){
    j->update_status=WU_DNS_FAILED;j->update_stage=WU_STAGE_DNS;
    j->step=IWL_JOIN_DONE;return 1;
   }
   j->step=IWL_JOIN_UPDATE_DNS_TX;return 1;
  }
#endif
  j->step=IWL_JOIN_DONE;return 1;
 }
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 if(j->step==IWL_JOIN_UPDATE_TCP_WAIT){
  if(!wifi_update_rx(&j->update,payload,len))return 0;
  if(wifi_update_done(&j->update)){
   j->update_status=j->update.status;j->update_stage=update_stage_value(&j->update);
   j->step=IWL_JOIN_DONE;
  }else if(wifi_update_has_tx(&j->update))j->step=IWL_JOIN_UPDATE_TCP_TX;
  return 1;
 }
#endif
 uint32_t src=0,dst=0;uint16_t sport=0,dport=0;const uint8_t*data=0;size_t n=0;
 if(!wifi_net_udp4_parse(payload,len,&src,&dst,&sport,&dport,&data,&n))return 0;
 if(j->step==IWL_JOIN_DHCP_WAIT){
  if(sport!=67||dport!=68)return 0;
  const enum wifi_dhcp_error e=wifi_dhcp_rx(&j->dhcp,data,n);
  if(e!=WIFI_DHCP_OK){fail(j,e==WIFI_DHCP_TIMEOUT?IWL_JOIN_ERR_TIMEOUT:IWL_JOIN_ERR_BAD_FRAME);return -1;}
  if(j->dhcp.phase==WIFI_DHCP_REQUEST_SEND){j->step=IWL_JOIN_DHCP_TX;return 1;}
  if(j->dhcp.phase==WIFI_DHCP_BOUND){
   const uint16_t txid=(uint16_t)(0x1200u|(j->join.frames_sent&0xffu));
   wifi_dns_start(&j->dns,"example.com",txid?txid:0x1201);
   if(j->dns.phase==WIFI_DNS_FAILED){fail(j,IWL_JOIN_ERR_BAD_PARAM);return -1;}
   j->step=IWL_JOIN_DNS_TX;return 1;
  }
  return 0;
 }
 if(j->step==IWL_JOIN_DNS_WAIT){
  if(sport!=53||dport!=53000)return 0;
  const enum wifi_dns_error e=wifi_dns_rx(&j->dns,data,n);
  if(e!=WIFI_DNS_OK){fail(j,e==WIFI_DNS_TIMEOUT?IWL_JOIN_ERR_TIMEOUT:IWL_JOIN_ERR_BAD_FRAME);return -1;}
  wifi_icmp_start(&j->icmp,j->dhcp.lease.address,j->dhcp.lease.gateway,0x564f,1,"VORAMNIA",8);
  if(j->icmp.phase==WIFI_ICMP_FAILED){fail(j,IWL_JOIN_ERR_BAD_PARAM);return -1;}
  j->step=IWL_JOIN_ICMP_TX;return 1;
 }
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 if(j->step==IWL_JOIN_UPDATE_DNS_WAIT){
  if(sport!=53||dport!=53001)return 0;
  const enum wifi_dns_error e=wifi_dns_rx(&j->update_dns,data,n);
  if(e!=WIFI_DNS_OK){update_failed(j,WU_DNS_FAILED,WU_STAGE_DNS);return 1;}
  wifi_update_set_ip(&j->update,j->update_dns.address);
  if(j->update.status!=WU_FETCHING||!j->update.has_ip){
   j->update_status=j->update.status;j->update_stage=update_stage_value(&j->update);
   j->step=IWL_JOIN_DONE;return 1;
  }
  j->step=IWL_JOIN_UPDATE_TCP_TX;return 1;
 }
#endif
 return 0;
}
int iwl8265_join_rx_frame(struct iwl8265_join_transport*j,const void*frame,size_t n){
 if(!j||!frame||n<4)return 0;
 const uint8_t*p=frame;
 if(p[1]||!(le16(p+2)&0x8000u))return 0; /* solicited replies belong to command path */
 if(p[0]!=RX_MPDU)return 0;
 p+=4;n-=4;
 if(n<MPDU_PREAMBLE+MPDU_STATUS)return 0;
 const unsigned count=le16(p),assist=le16(p+2);
 if(count!=n-MPDU_PREAMBLE-MPDU_STATUS||(assist&0xe000u))return 0;
 const uint32_t status=le32(p+MPDU_PREAMBLE+count);
 if((status&3u)!=3u)return 0; /* require good FCS and no overrun */
 const uint8_t*f=p+MPDU_PREAMBLE;
 const unsigned sec=(status>>8)&7u;
 if(count<24)return 0;
 const unsigned fc=le16(f);
 if((fc&0x0cu)==0x00u){
  if(sec)return 0;
  return mgmt_rx(j,f,count);
 }
 if((fc&0x0cu)!=0x08u)return 0;
 const int eapol_step=j->step==IWL_JOIN_EAPOL1_WAIT||j->step==IWL_JOIN_EAPOL3_WAIT;
 const int data_step=j->step==IWL_JOIN_DHCP_WAIT||j->step==IWL_JOIN_DNS_WAIT||j->step==IWL_JOIN_ICMP_WAIT
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  ||j->step==IWL_JOIN_UPDATE_DNS_WAIT||j->step==IWL_JOIN_UPDATE_TCP_WAIT
#endif
  ;
 if(eapol_step&&sec!=0)return 0;
 if(data_step){
  if(sec!=2||!(status&(1u<<3))||!(status&(1u<<5))||!(status&(1u<<6))||!(status&(1u<<11))){
   if(!wifi_equal(f+4,j->sta,6)||!wifi_equal(f+10,j->bssid,6))return 0;
   fail(j,!(status&(1u<<3))?IWL_JOIN_ERR_WRONG_SECURITY:IWL_JOIN_ERR_BAD_MIC);
   return -1;
  }
 }
 uint8_t tmp[2048];
 if(count>sizeof tmp)return 0;
 copy(tmp,f,count);
 tmp[1]&=~0x40; /* accept a protected frame after firmware decryption */
 uint16_t ethertype=0;const uint8_t*payload=0;size_t plen=0;
 if(!wifi_dot11_unwrap(tmp,count,j->bssid,j->sta,1,&ethertype,&payload,&plen))return 0;
 if(ethertype==0x888e)return eapol_rx(j,payload,plen);
 if(ethertype==0x0800)return ipv4_rx(j,payload,plen);
 return 0;
}
int iwl8265_join_page(struct iwl8265_join_transport*j,const void*page,size_t n){
 if(!j||!page||n!=IWL_RX_PAGE)return 0;
 const uint8_t*p=page;
 for(size_t i=0;i<n;){
  const uint32_t tag=le32(p+i);
  if(tag==0x55550000u)return 1;
  const size_t count=tag&0x3fffu;
  if((tag&0x3f0000u)||count<4||count>n-i-4)return 0;
  if(iwl8265_join_rx_frame(j,p+i+4,count)<0){
   if(j->step==IWL_JOIN_FAILED)return 1;
   return 0;
  }
  i+=(count+4+63u)&~63u;
 }
 return 1;
}
int iwl8265_join_timeout(struct iwl8265_join_transport*j){
 if(!j||j->step==IWL_JOIN_FAILED||j->step==IWL_JOIN_DONE)return 0;
 switch(j->step){
 case IWL_JOIN_AUTH_WAIT:
 case IWL_JOIN_ASSOC_WAIT:
 case IWL_JOIN_EAPOL1_WAIT:
 case IWL_JOIN_EAPOL3_WAIT: {
  if(!wifi_join_timeout(&j->join)){fail(j,IWL_JOIN_ERR_TIMEOUT);return 0;}
  if(j->join.phase==WIFI_JOIN_AUTH_SEND)j->step=IWL_JOIN_AUTH_TX;
  else if(j->join.phase==WIFI_JOIN_ASSOC_SEND)j->step=IWL_JOIN_ASSOC_TX;
  else if(j->join.phase==WIFI_JOIN_EAPOL2_SEND)j->step=IWL_JOIN_EAPOL2_TX;
  return 1;
 }
 case IWL_JOIN_DHCP_WAIT:
  if(!wifi_dhcp_timeout(&j->dhcp)){fail(j,IWL_JOIN_ERR_TIMEOUT);return 0;}
  j->step=IWL_JOIN_DHCP_TX;return 1;
 case IWL_JOIN_DNS_WAIT:
  if(!wifi_dns_timeout(&j->dns)){fail(j,IWL_JOIN_ERR_TIMEOUT);return 0;}
  j->step=IWL_JOIN_DNS_TX;return 1;
 case IWL_JOIN_ICMP_WAIT:
  if(!wifi_icmp_timeout(&j->icmp)){fail(j,IWL_JOIN_ERR_TIMEOUT);return 0;}
  j->step=IWL_JOIN_ICMP_TX;return 1;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_WAIT:
  if(!wifi_dns_timeout(&j->update_dns)){update_failed(j,WU_DNS_FAILED,WU_STAGE_DNS);return 1;}
  j->step=IWL_JOIN_UPDATE_DNS_TX;return 1;
 case IWL_JOIN_UPDATE_TCP_WAIT:
  if(!wifi_update_timeout(&j->update)){
   update_failed(j,j->update.status,update_stage_value(&j->update));return 1;
  }
  j->step=IWL_JOIN_UPDATE_TCP_TX;return 1;
#endif
 default:return 0;
 }
}
