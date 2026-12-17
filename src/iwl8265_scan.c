#include "iwl8265_scan.h"

static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){w16(p,v);w16(p+2,v>>16);}
static unsigned channel(unsigned index){
 if(index<14)return index+1;
 if(index<42)return 36+(index-14)*4;
 return 149+(index-42)*4;
}
static int rx20(unsigned flags){
 return (flags&0x101u)==0x101u&&flags!=0xffffu; /* VALID and 20 MHz, never erased data */
}

int iwl8265_scan_mcc_read(const void*payload,size_t length,uint64_t*out){
 if(!out)return 0;
 *out=0;
 if(!payload||length!=16u+IWL_SCAN_BOARD_CHANNELS*4u)return 0;
 const uint8_t*p=payload;
 const unsigned lo=p[4],hi=p[5];
 /* Only accepted new or same channel profiles with the complete
    extended channel map. Firmware world-domain 00 is allowed; even
    that map still intersects the platform's independent policy. */
 if(le32(p)>1||le32(p+12)!=IWL_SCAN_BOARD_CHANNELS||
    !((lo=='0'&&hi=='0')||(lo>='A'&&lo<='Z'&&hi>='A'&&hi<='Z')))return 0;
 uint64_t map=0;
 for(unsigned i=0;i<IWL_SCAN_BOARD_CHANNELS;i++)
  if(rx20(le16(p+16+4*i)))map|=1ull<<i;
 *out=map;
 return map!=0;
}

int iwl8265_scan_build(const struct iwl8265_fw_profile*f,const struct iwl8265_scan_board*b,
 unsigned ready,uint64_t firmware_rx20,uint64_t platform_rx20,uint32_t uid,unsigned mac,
 struct iwl8265_scan_request*out){
 if(!out)return 0;
 *out=(struct iwl8265_scan_request){0};
 if(!f||!b||ready!=IWL_SCAN_READY||mac>=4||!b->lar||
    !f->lar||!f->umac_scan||f->scan_channels!=IWL_SCAN_FW_SLOTS||
    f->scan_abi!=7||f->scan_config_abi!=2||!f->adaptive_dwell||
    f->adaptive_dwell_v2||f->scan_ext_tail||
    ((b->rx20|firmware_rx20|platform_rx20)&~IWL_SCAN_CHANNEL_MASK))return 0;
 const uint64_t channels=b->rx20&firmware_rx20&platform_rx20;
 if(!channels)return 0;
 uint8_t*p=out->bytes;
 w32(p+4,uid);
 w32(p+8,6); /* driver priority, not an over-the-air priority */
 w16(p+12,(1u<<2)|(1u<<3)|(1u<<13)); /* pass all, force passive, adaptive dwell */
 p[15]=(uint8_t)mac;
 p[16]=10;p[17]=110;p[18]=44;p[19]=2;p[20]=10;
 w16(p+22,300); /* adaptive dwell ceiling; no directed scan */
 w32(p+40,6);
 unsigned used=0;
 for(unsigned i=0;i<IWL_SCAN_BOARD_CHANNELS;i++)if(channels&(1ull<<i)){
  uint8_t*s=p+IWL_SCAN_V7_FIXED+used++*IWL_SCAN_SLOT_BYTES;
  s[4]=(uint8_t)channel(i);
  s[5]=1; /* exactly one pass, no SSID flags or repeated interval */
 }
 p[45]=(uint8_t)used;
 p[IWL_SCAN_V7_FIXED+IWL_SCAN_FW_SLOTS*IWL_SCAN_SLOT_BYTES+2]=1;
 /* The probe templates and every directed SSID slot remain all zero. */
 out->channels=channels;out->uid=uid;out->count=used;
 return 1;
}
#ifdef VORAMNIA_8265_JOIN_LAB
static int rsn_wpa2(const uint8_t*v,size_t n){
 if(!v||n<12)return 0;
 if(le16(v)!=1)return 0; /* RSN version 1 only */
 if(v[2]!=0||v[3]!=0x0f||v[4]!=0xac||v[5]!=4)return 0; /* group CCMP */
 size_t at=6;
 if(at+2>n)return 0;
 const unsigned pc=le16(v+at);at+=2;
 if(pc<1||pc>4||at+pc*4u>n)return 0;
 int ccmp=0;
 for(unsigned i=0;i<pc;i++){
  const uint8_t*s=v+at+4*i;
  if(s[0]!=0||s[1]!=0x0f||s[2]!=0xac)return 0;
  if(s[3]==4)ccmp=1;
 }
 if(!ccmp)return 0;
 at+=pc*4u;
 if(at+2>n)return 0;
 const unsigned ac=le16(v+at);at+=2;
 if(ac<1||ac>4||at+ac*4u>n)return 0;
 int psk=0;
 for(unsigned i=0;i<ac;i++){
  const uint8_t*s=v+at+4*i;
  if(s[0]!=0||s[1]!=0x0f||s[2]!=0xac)return 0;
  if(s[3]==2)psk=1;
 }
 if(!psk)return 0;
 at+=ac*4u;
 if(at+2>n)return 0; /* RSN capabilities */
 at+=2;
 if(at<n){
  if(at+2>n)return 0;
  const unsigned pmk=le16(v+at);at+=2;
  if(pmk>4||at+pmk*16u>n)return 0;
  at+=pmk*16u;
 }
 return at==n;
}
#endif
static int read_beacon(uint64_t channels,unsigned channel_num,
 const void*frame,size_t size,struct iwl8265_scan_beacon*out){
 if(!out)return 0;
 *out=(struct iwl8265_scan_beacon){0};
 if(!channels||!frame||size<38||size>2304)return 0;
 unsigned in_plan=0;
 for(unsigned i=0;i<IWL_SCAN_BOARD_CHANNELS;i++)
  if(channel(i)==channel_num&&(channels&(1ull<<i)))in_plan=1;
 if(!in_plan)return 0;
 const uint8_t*p=frame;
 if(p[0]!=0x80||p[1]||(p[16]&1u))return 0; /* plain beacon, individual BSSID */
 const unsigned caps=le16(p+34);
 if((caps&3u)!=1)return 0; /* infrastructure only */
 struct iwl8265_scan_beacon b={.channel=(uint8_t)channel_num,.privacy=(caps&16u)!=0};
 unsigned any=0,ssid=0,ds=0;
#ifdef VORAMNIA_8265_JOIN_LAB
 unsigned rsn=0;
#endif
 for(unsigned i=0;i<6;i++){b.bssid[i]=p[16+i];any|=b.bssid[i];}
 if(!any)return 0;
 for(size_t at=36;at<size;){
  if(size-at<2)return 0;
  const unsigned id=p[at],n=p[at+1];at+=2;
  if(n>size-at)return 0;
  if(!id){
   if(ssid++||n>sizeof b.ssid)return 0;
   b.ssid_len=(uint8_t)n;
   for(unsigned j=0;j<n;j++)b.ssid[j]=p[at+j];
  }else if(id==3){
   if(ds++||n!=1||p[at]!=channel_num)return 0;
  }
#ifdef VORAMNIA_8265_JOIN_LAB
  else if(id==48){
   if(rsn++||!rsn_wpa2(p+at,n))b.wpa2=0;
   else b.wpa2=1;
  }
#endif
  at+=n;
 }
 if(!ssid)return 0;
 *out=b;
 return 1;
}


int iwl8265_scan_read_beacon(const struct iwl8265_scan_request*r,unsigned channel_num,
 const void*frame,size_t size,struct iwl8265_scan_beacon*out){
 return read_beacon(r&&r->count?r->channels:0,channel_num,frame,size,out);
}

int iwl8265_scan_survey_start(struct iwl8265_scan_survey*s,const struct iwl8265_scan_request*r){
 if(!s)return 0;
 *s=(struct iwl8265_scan_survey){0};
 if(!r||!r->count||r->count>IWL_SCAN_BOARD_CHANNELS||!r->channels||
    (r->channels&~IWL_SCAN_CHANNEL_MASK))return 0;
 s->channels=r->channels;s->uid=r->uid;s->phase=IWL_SCAN_PENDING;
 return 1;
}
static int same_bssid(const struct iwl8265_scan_beacon*a,const struct iwl8265_scan_beacon*b){
 for(unsigned i=0;i<6;i++)if(a->bssid[i]!=b->bssid[i])return 0;
 return 1;
}
int iwl8265_scan_survey_beacon(struct iwl8265_scan_survey*s,unsigned rx_channel,
 const void*frame,size_t size){
 struct iwl8265_scan_beacon b;
 if(!s||s->phase!=IWL_SCAN_PENDING||s->count>IWL_SCAN_NETWORK_LIMIT||
    !read_beacon(s->channels,rx_channel,frame,size,&b))return 0;
 for(unsigned i=0;i<s->count;i++)if(same_bssid(s->entries+i,&b)){
  /* Keep the first named observation for that BSSID in this scan. A
     later hidden beacon must not erase it. Association is separate. */
  if(!s->entries[i].ssid_len&&b.ssid_len)s->entries[i]=b;
  return 1;
 }
 if(s->count==IWL_SCAN_NETWORK_LIMIT)return 0;
 s->entries[s->count++]=b;
 return 1;
}
void iwl8265_scan_survey_discard(struct iwl8265_scan_survey*s){
 if(s){*s=(struct iwl8265_scan_survey){0};s->phase=IWL_SCAN_DISCARDED;}
}
#ifdef VORAMNIA_8265_JOIN_LAB
int iwl8265_scan_select(const struct iwl8265_scan_survey*s,const uint8_t*ssid,size_t len,
 struct iwl8265_scan_target*target,enum iwl8265_scan_match*match){
 if(target)for(size_t i=0;i<sizeof *target;i++)((uint8_t*)target)[i]=0;
 if(match)*match=IWL_SCAN_MATCH_NONE;
 if(!s||!ssid||!target||!match||!len||len>32||
    s->phase!=IWL_SCAN_DONE||s->count>IWL_SCAN_NETWORK_LIMIT)return 0;
 int insecure=0;
 for(unsigned i=0;i<s->count;i++){
  const struct iwl8265_scan_beacon*b=s->entries+i;
  if(b->ssid_len!=len)continue;
  uint8_t diff=0;
  for(size_t j=0;j<len;j++)diff|=(uint8_t)(b->ssid[j]^ssid[j]);
  if(diff)continue;
  if(!b->privacy||!b->wpa2){insecure=1;continue;}
  unsigned nonzero=0;
  for(unsigned j=0;j<6;j++)nonzero|=b->bssid[j];
  if(!nonzero||!b->channel)continue;
  for(unsigned j=0;j<6;j++)target->bssid[j]=b->bssid[j];
  target->channel=b->channel;
  *match=IWL_SCAN_MATCH_WPA2;
  return 1;
 }
 *match=insecure?IWL_SCAN_MATCH_NOT_WPA2:IWL_SCAN_MATCH_NONE;
 return 1;
}
#endif
int iwl8265_scan_survey_complete(struct iwl8265_scan_survey*s,const void*payload,size_t n){
 if(!s||s->phase!=IWL_SCAN_PENDING||!payload||n<4)return 0;
 const uint8_t*p=payload;
 if(le32(p)!=s->uid)return 0;
 if(n!=16||p[6]!=1||s->count>IWL_SCAN_NETWORK_LIMIT){
  iwl8265_scan_survey_discard(s);return -1;
 }
 s->phase=IWL_SCAN_DONE;
 return 1;
}
