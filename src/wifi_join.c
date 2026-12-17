#include "wifi_join.h"
#include "wifi_crypto.h"

enum { EAPOL_MIN=99, MIC_OFF=81, KEY_DATA_OFF=99, MAX_EAPOL=384 };
static const uint8_t rsn_ie[22]={
 48,20,1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0
};
static const uint8_t rates[10]={1,8,0x82,0x84,0x8b,0x96,0x0c,0x12,0x18,0x24};

static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void w16le(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static unsigned be16(const uint8_t*p){return ((unsigned)p[0]<<8)|p[1];}
static void w16be(uint8_t*p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static uint64_t be64(const uint8_t*p){
 uint64_t v=0;
 for(unsigned i=0;i<8;i++)v=(v<<8)|p[i];
 return v;
}
static void w64be(uint8_t*p,uint64_t v){
 for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(v>>(56-8*i));
}
static void copy_bytes(uint8_t*d,const uint8_t*s,size_t n){
 for(size_t i=0;i<n;i++)d[i]=s[i];
}
static int zero_bytes(const uint8_t*p,size_t n){
 uint8_t x=0;
 for(size_t i=0;i<n;i++)x|=p[i];
 return x==0;
}
static void fail(struct wifi_join*j,enum wifi_join_error e){
 j->phase=WIFI_JOIN_FAILED;j->error=(uint8_t)e;
 wifi_secure_wipe(j->ptk,sizeof j->ptk);
 wifi_secure_wipe(j->gtk,sizeof j->gtk);
 wifi_secure_wipe(j->pmk,sizeof j->pmk);
 j->gtk_len=0;
}
void wifi_join_wipe(struct wifi_join*j){
 if(j)wifi_secure_wipe(j,sizeof *j);
}
int wifi_join_begin(struct wifi_join*j,const struct wifi_credentials*c,
                    const uint8_t bssid[6],const uint8_t sta[6],uint8_t channel,
                    const uint8_t snonce[32]){
 if(!j)return 0;
 wifi_join_wipe(j);
 if(!c||!wifi_credentials_valid(c)||!bssid||!sta||!snonce||!channel)return 0;
 uint8_t any=0,nonce_any=0;
 for(unsigned i=0;i<6;i++){any|=bssid[i];any|=sta[i];}
 for(unsigned i=0;i<32;i++)nonce_any|=snonce[i];
 if(!any||!nonce_any)return 0;
 if((sta[0]&1u)||!(sta[0]&2u))return 0;
 copy_bytes(j->bssid,bssid,6);copy_bytes(j->sta,sta,6);
 j->ssid_len=c->ssid_len;copy_bytes(j->ssid,c->ssid,c->ssid_len);
 copy_bytes(j->snonce,snonce,32);
 j->channel=channel;
 wifi_wpa2_pmk(c->pass,c->pass_len,c->ssid,c->ssid_len,j->pmk);
 j->phase=WIFI_JOIN_AUTH_SEND;
 return 1;
}

static void mgmt_header(uint8_t*out,unsigned fc,const uint8_t*da,const uint8_t*sa,
                        const uint8_t*bssid,unsigned seq){
 w16le(out,fc);w16le(out+2,0);
 copy_bytes(out+4,da,6);copy_bytes(out+10,sa,6);copy_bytes(out+16,bssid,6);
 w16le(out+22,(seq&0xfff)<<4);
}
static int build_auth(const struct wifi_join*j,uint8_t*out,size_t cap){
 if(cap<30)return -1;
 mgmt_header(out,0x00b0,j->bssid,j->sta,j->bssid,j->frames_sent);
 w16le(out+24,0); /* Open System */
 w16le(out+26,1); /* request */
 w16le(out+28,0);
 return 30;
}
static int build_assoc(const struct wifi_join*j,uint8_t*out,size_t cap){
 const size_t len=24+4+2+(size_t)j->ssid_len+sizeof rsn_ie+sizeof rates;
 if(cap<len||!j->ssid_len||j->ssid_len>32)return -1;
 mgmt_header(out,0x0000,j->bssid,j->sta,j->bssid,j->frames_sent);
 w16le(out+24,0x0411); /* ESS + privacy + short slot */
 w16le(out+26,10);     /* listen interval */
 size_t at=28;
 out[at++]=0;out[at++]=(uint8_t)j->ssid_len;
 copy_bytes(out+at,j->ssid,j->ssid_len);at+=j->ssid_len;
 copy_bytes(out+at,rsn_ie,sizeof rsn_ie);at+=sizeof rsn_ie;
 copy_bytes(out+at,rates,sizeof rates);at+=sizeof rates;
 return (int)at;
}
static int build_eapol_key(uint8_t*out,size_t cap,const uint8_t ptk[48],
                           unsigned key_info,uint64_t replay,const uint8_t nonce[32],
                           const uint8_t*key_data,size_t kd_len){
 const size_t total=(size_t)EAPOL_MIN+kd_len;
 if(!out||!ptk||cap<total||kd_len>MAX_EAPOL||total>MAX_EAPOL)return -1;
 for(size_t i=0;i<total;i++)out[i]=0;
 out[0]=2;out[1]=3; /* EAPOL v2, key */
 w16be(out+2,95+(unsigned)kd_len);
 out[4]=2; /* WPA2 key descriptor */
 w16be(out+5,key_info);w16be(out+7,16);
 w64be(out+9,replay);
 if(nonce)copy_bytes(out+17,nonce,32);
 w16be(out+97,(unsigned)kd_len);
 if(kd_len)copy_bytes(out+KEY_DATA_OFF,key_data,kd_len);
 uint8_t mac[20];
 wifi_hmac_sha1(ptk,16,out,total,mac);
 copy_bytes(out+MIC_OFF,mac,16);
 wifi_secure_wipe(mac,sizeof mac);
 return (int)total;
}
static int build_msg2(const struct wifi_join*j,uint8_t*out,size_t cap){
 return build_eapol_key(out,cap,j->ptk,0x010a,j->replay,j->snonce,rsn_ie,sizeof rsn_ie);
}
static int build_msg4(const struct wifi_join*j,uint8_t*out,size_t cap){
 return build_eapol_key(out,cap,j->ptk,0x030a,j->replay,0,0,0);
}
int wifi_join_next(struct wifi_join*j,uint8_t*out,size_t cap){
 if(!j||!out)return -1;
 int n=-1;
 switch(j->phase){
 case WIFI_JOIN_AUTH_SEND:n=build_auth(j,out,cap);if(n>0)j->phase=WIFI_JOIN_AUTH_WAIT;break;
 case WIFI_JOIN_ASSOC_SEND:n=build_assoc(j,out,cap);if(n>0)j->phase=WIFI_JOIN_ASSOC_WAIT;break;
 case WIFI_JOIN_EAPOL2_SEND:n=build_msg2(j,out,cap);if(n>0)j->phase=WIFI_JOIN_EAPOL3_WAIT;break;
 case WIFI_JOIN_EAPOL4_SEND:n=build_msg4(j,out,cap);if(n>0)j->phase=WIFI_JOIN_DONE;break;
 default:return 0;
 }
 if(n<0){fail(j,WIFI_JOIN_BAD_PARAM);return -1;}
 if(n>0)j->frames_sent++;
 return n;
}
static int conf_frame(const uint8_t*p,size_t len,unsigned fc,const uint8_t*da,
                      const uint8_t*sa,const uint8_t*bssid){
 return p&&len>=30&&le16(p)==fc&&wifi_equal(p+4,da,6)&&wifi_equal(p+10,sa,6)&&
        wifi_equal(p+16,bssid,6);
}
enum wifi_join_error wifi_join_rx_mgmt(struct wifi_join*j,const void*data,size_t len){
 if(!j||!data||len<24)return WIFI_JOIN_BAD_PARAM;
 if(j->phase==WIFI_JOIN_FAILED)return (enum wifi_join_error)j->error;
 const uint8_t*p=data;
 if(j->phase==WIFI_JOIN_AUTH_WAIT){
  if(!conf_frame(p,len,0x00b0,j->sta,j->bssid,j->bssid)){fail(j,WIFI_JOIN_BAD_FRAME);return WIFI_JOIN_BAD_FRAME;}
  const unsigned alg=le16(p+24),seq=le16(p+26),status=le16(p+28);
  if(alg!=0||seq!=2){fail(j,WIFI_JOIN_BAD_FRAME);return WIFI_JOIN_BAD_FRAME;}
  if(status){fail(j,WIFI_JOIN_REJECTED);return WIFI_JOIN_REJECTED;}
  j->retries=0;j->phase=WIFI_JOIN_ASSOC_SEND;return WIFI_JOIN_OK;
 }
 if(j->phase==WIFI_JOIN_ASSOC_WAIT){
  if(!conf_frame(p,len,0x0010,j->sta,j->bssid,j->bssid)){fail(j,WIFI_JOIN_BAD_FRAME);return WIFI_JOIN_BAD_FRAME;}
  const unsigned cap=le16(p+24),status=le16(p+26);
  if(status){fail(j,WIFI_JOIN_REJECTED);return WIFI_JOIN_REJECTED;}
  if(!(cap&0x10)){fail(j,WIFI_JOIN_WRONG_SECURITY);return WIFI_JOIN_WRONG_SECURITY;}
  j->retries=0;j->phase=WIFI_JOIN_EAPOL1_WAIT;return WIFI_JOIN_OK;
 }
 fail(j,WIFI_JOIN_STATE);return WIFI_JOIN_STATE;
}
struct eapol_view {
 const uint8_t*frame;
 size_t total;
 const uint8_t*key_data;
 size_t key_data_len;
 unsigned key_info,key_len;
 uint64_t replay;
 const uint8_t*nonce,*mic;
};
static int parse_eapol(const void*data,size_t len,struct eapol_view*v){
 if(!data||!v||len<EAPOL_MIN||len>MAX_EAPOL)return 0;
 const uint8_t*p=data;
 if(p[0]!=2||p[1]!=3||p[4]!=2)return 0;
 const unsigned body=be16(p+2);
 if(body<95||4u+body!=len)return 0;
 const unsigned kd=be16(p+97);
 if(kd!=body-95||kd>254)return 0;
 v->frame=p;v->total=len;v->key_info=be16(p+5);v->key_len=be16(p+7);
 v->replay=be64(p+9);v->nonce=p+17;v->mic=p+MIC_OFF;
 v->key_data=p+KEY_DATA_OFF;v->key_data_len=kd;
 return 1;
}
static int eapol_mic_ok(const struct wifi_join*j,const struct eapol_view*v){
 if(!j||!v||v->total>MAX_EAPOL)return 0;
 uint8_t tmp[MAX_EAPOL];
 copy_bytes(tmp,v->frame,v->total);
 for(unsigned i=0;i<16;i++)tmp[MIC_OFF+i]=0;
 uint8_t mac[20];
 wifi_hmac_sha1(j->ptk,16,tmp,v->total,mac);
 const int ok=wifi_equal(mac,v->mic,16);
 wifi_secure_wipe(tmp,sizeof tmp);wifi_secure_wipe(mac,sizeof mac);
 return ok;
}
static enum wifi_join_error parse_kdes(struct wifi_join*j,const uint8_t*data,size_t len){
 size_t at=0;
 int saw_gtk=0;
 while(at<len){
  if(len-at<2){return WIFI_JOIN_BAD_FRAME;}
  const uint8_t id=data[at],n=data[at+1];
  at+=2;
  if(n>len-at)return WIFI_JOIN_BAD_FRAME;
  if(id==0xdd&&n>=4){
   const uint8_t*q=data+at;
   if(q[0]==0&&q[1]==0x0f&&q[2]==0xac&&q[3]==1){
    if(saw_gtk||n<8||(q[4]&0xf8u)||q[5]!=0)return WIFI_JOIN_BAD_FRAME;
    const size_t glen=n-6;
    if(glen!=16&&glen!=32)return WIFI_JOIN_BAD_FRAME;
    j->gtk_key_id=q[4]&3u;
    j->gtk_len=(uint8_t)glen;
    copy_bytes(j->gtk,q+6,glen);
    saw_gtk=1;
   }
  }
  at+=n;
 }
 return saw_gtk?WIFI_JOIN_OK:WIFI_JOIN_BAD_FRAME;
}
static enum wifi_join_error rx_msg1(struct wifi_join*j,const struct eapol_view*v){
 if((v->key_info&7u)!=2||v->key_len!=16||!(v->key_info&0x0080u)||
    (v->key_info&0x0140u)||(v->key_info&0x0e00u)||(v->key_info&0x1000u)||
    v->key_data_len!=0||v->replay==0||zero_bytes(v->nonce,32)!=0||
    !zero_bytes(v->mic,16)){
  return WIFI_JOIN_BAD_FRAME;
 }
 if(j->phase!=WIFI_JOIN_EAPOL1_WAIT&&j->phase!=WIFI_JOIN_EAPOL3_WAIT)return WIFI_JOIN_STATE;
 if(j->replay&&v->replay<j->replay)return WIFI_JOIN_REPLAY;
 j->replay=v->replay;
 copy_bytes(j->anonce,v->nonce,32);
 wifi_wpa2_ptk(j->pmk,j->bssid,j->sta,j->anonce,j->snonce,j->ptk);
 j->retries=0;j->phase=WIFI_JOIN_EAPOL2_SEND;
 return WIFI_JOIN_OK;
}
static enum wifi_join_error rx_msg3(struct wifi_join*j,const struct eapol_view*v){
 if(j->phase!=WIFI_JOIN_EAPOL3_WAIT)return WIFI_JOIN_STATE;
 if((v->key_info&7u)!=2||v->key_len!=16||!(v->key_info&0x0008u)||
    !(v->key_info&0x0080u)||!(v->key_info&0x0100u)||!(v->key_info&0x0200u)||
    !(v->key_info&0x0040u)||(v->key_info&0x0c00u)||!(v->key_info&0x1000u)||
    v->key_data_len<8||zero_bytes(v->nonce,32)!=0||
    !wifi_equal(v->nonce,j->anonce,32))return WIFI_JOIN_BAD_FRAME;
 if(v->replay<j->replay){fail(j,WIFI_JOIN_REPLAY);return WIFI_JOIN_REPLAY;}
 if(!eapol_mic_ok(j,v)){fail(j,WIFI_JOIN_BAD_MIC);return WIFI_JOIN_BAD_MIC;}
 uint8_t plain[160];
 const size_t plain_len=wifi_aes_key_unwrap(j->ptk+16,v->key_data,v->key_data_len,plain,sizeof plain);
 if(!plain_len){fail(j,WIFI_JOIN_BAD_FRAME);return WIFI_JOIN_BAD_FRAME;}
 const enum wifi_join_error e=parse_kdes(j,plain,plain_len);
 wifi_secure_wipe(plain,sizeof plain);
 if(e!=WIFI_JOIN_OK){fail(j,e);return e;}
 j->replay=v->replay;j->retries=0;j->phase=WIFI_JOIN_EAPOL4_SEND;
 return WIFI_JOIN_OK;
}
enum wifi_join_error wifi_join_rx_eapol(struct wifi_join*j,const void*data,size_t len){
 if(!j||!data)return WIFI_JOIN_BAD_PARAM;
 if(j->phase==WIFI_JOIN_FAILED)return (enum wifi_join_error)j->error;
 struct eapol_view v;
 if(!parse_eapol(data,len,&v)){fail(j,WIFI_JOIN_BAD_FRAME);return WIFI_JOIN_BAD_FRAME;}
 enum wifi_join_error e;
 if(!(v.key_info&0x0100u))e=rx_msg1(j,&v);
 else e=rx_msg3(j,&v);
 if(e==WIFI_JOIN_REPLAY)fail(j,e);
 else if(e!=WIFI_JOIN_OK&&j->phase!=WIFI_JOIN_FAILED)fail(j,e);
 return e;
}
int wifi_join_timeout(struct wifi_join*j){
 if(!j||j->phase==WIFI_JOIN_FAILED||j->phase==WIFI_JOIN_DONE)return 0;
 if(j->retries>=4){fail(j,WIFI_JOIN_TIMEOUT);return 0;}
 j->retries++;
 if(j->phase==WIFI_JOIN_AUTH_WAIT){j->phase=WIFI_JOIN_AUTH_SEND;return 1;}
 if(j->phase==WIFI_JOIN_ASSOC_WAIT){j->phase=WIFI_JOIN_ASSOC_SEND;return 1;}
 if(j->phase==WIFI_JOIN_EAPOL3_WAIT){j->phase=WIFI_JOIN_EAPOL2_SEND;return 1;}
 if(j->phase==WIFI_JOIN_EAPOL1_WAIT)return 1;
 return 1;
}
int wifi_dot11_wrap(uint8_t*out,size_t cap,const uint8_t bssid[6],const uint8_t sta[6],
                    int from_ap,uint16_t ethertype,const void*payload,size_t len){
 if(!out||!bssid||!sta||(!payload&&len)||cap<32+len)return 0;
 const uint8_t*in=payload;
 const uint8_t*da=from_ap?sta:bssid,*sa=from_ap?bssid:sta;
 const unsigned fc=from_ap?0x0208u:0x0108u;
 mgmt_header(out,fc,da,sa,bssid,1);
 static const uint8_t llc[6]={0xaa,0xaa,0x03,0x00,0x00,0x00};
 copy_bytes(out+24,llc,6);
 w16be(out+30,ethertype);
 if(len)copy_bytes(out+32,in,len);
 return (int)(32+len);
}
int wifi_dot11_unwrap(const uint8_t*in,size_t len,const uint8_t bssid[6],const uint8_t sta[6],
                      int from_ap,uint16_t*ethertype,const uint8_t**payload,size_t*plen){
 if(!in||!bssid||!sta||!ethertype||!payload||!plen||len<32)return 0;
 const unsigned want=from_ap?0x0208u:0x0108u;
 if(le16(in)!=want)return 0;
 const uint8_t*da=from_ap?sta:bssid,*sa=from_ap?bssid:sta;
 if(!wifi_equal(in+4,da,6)||!wifi_equal(in+10,sa,6)||!wifi_equal(in+16,bssid,6))return 0;
 static const uint8_t llc[6]={0xaa,0xaa,0x03,0x00,0x00,0x00};
 if(!wifi_equal(in+24,llc,6))return 0;
 *ethertype=(uint16_t)be16(in+30);
 *payload=in+32;*plen=len-32;
 return 1;
}
