#include "iwl8265_survey_transport.h"

enum { DQA_GROUP=5,DQA=0,MCC=0xc8,AUX=0x18,PHY=8,SCAN_GROUP=1,
       CONFIG=0x0c,REQUEST=0x0d,COMPLETE=0x0f,SCAN_UID=0x100 };
static unsigned le16(const uint8_t*p){return p[0]|(unsigned)p[1]<<8;}
static uint32_t le32(const uint8_t*p){return le16(p)|(uint32_t)le16(p+2)<<16;}
static void u16(uint8_t*p,unsigned x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void u32(uint8_t*p,uint32_t x){u16(p,x&65535u);u16(p+2,x>>16);}
void iwl8265_survey_wipe(struct iwl8265_survey_transport*t){
 if(t){
  volatile uint8_t*p=(volatile uint8_t*)t;
  for(size_t i=0;i<sizeof(*t);i++)p[i]=0;
 }
}
int iwl8265_survey_begin(struct iwl8265_survey_transport*t,const struct iwl8265_fw_profile*f,
 const struct iwl8265_scan_board*b,const struct iwl8265_calibration*c,uint64_t epoch,uint64_t policy){
 if(!t||t->step||!f||!b||!c||!epoch||c->epoch!=epoch||c->phase!=IWL_CAL_READY||
    c->board_channels!=b->rx20||!f->lar||!f->lar_v3||!f->mcc_current||
    !f->umac_scan||f->scan_abi!=7||f->scan_config_abi!=2||!f->adaptive_dwell||
    f->adaptive_dwell_v2||f->scan_ext_tail||f->command_queue||!b->lar||
    !(policy&b->rx20)||(policy&~IWL_SURVEY_BOOT_POLICY))return 0;
 t->board=*b;
 t->board.tx_ant=c->tx_ant;
 t->board.rx_ant=(c->phy>>20)&7u;
 if(!t->board.tx_ant||!t->board.rx_ant||(t->board.tx_ant&~7u))return 0;
 t->profile=f;t->step=IWL_SURVEY_DQA;t->policy=policy;t->epoch=epoch;
 return 1;
}
static unsigned first_chan(uint64_t c){
 for(unsigned i=0;i<11;i++)if(c&(UINT64_C(1)<<i))return i+1;
 return 0;
}
static unsigned config(const struct iwl8265_survey_transport*t,uint8_t*p){
 unsigned n=0;
 for(unsigned i=0;i<11;i++)if(t->channels&(UINT64_C(1)<<i))p[44+n++]=(uint8_t)(i+1);
 if(!n)return 0;
 /* Activate exactly this list; default channel flags remain zero, so
    passive reception can never be upgraded to active by those flags. */
 const uint32_t flags=1u|(1u<<2)|(1u<<8)|(1u<<9)|(1u<<10)|(1u<<11)|
   (1u<<13)|(1u<<14)|(1u<<15)|(1u<<17)|(n<<26);
 u32(p,flags);u32(p+4,t->board.tx_ant);u32(p+8,t->board.rx_ant);
 u32(p+12,0x0fff0fffu);
 p[32]=10;p[33]=110;p[34]=44;p[35]=90;
 p[36]=2;p[41]=1; /* locally administered context address, not the user's MAC */
 p[42]=IWL_SURVEY_AUX_ID;
 return IWL_SURVEY_CONFIG_BYTES;
}
int iwl8265_survey_build(struct iwl8265_survey_transport*t,uint8_t*p,size_t cap,
 uint8_t*op,uint8_t*group,unsigned*n){
 if(!t||!p||!op||!group||!n||t->pending||cap<IWL_SCAN_V7_BYTES)return 0;
 for(unsigned i=0;i<IWL_SCAN_V7_BYTES;i++)p[i]=0;
 unsigned count=0;
 uint8_t command=0,g=0;
 switch(t->step){
 case IWL_SURVEY_DQA:g=DQA_GROUP;command=DQA;count=4;break; /* HCMD queue 0 */
 case IWL_SURVEY_MCC:
  command=MCC;p[0]='Z';p[1]='Z';p[2]=0x10;count=28;break; /* existing firmware setting, no country override */
 case IWL_SURVEY_AUX:
  command=AUX;u16(p+2,0xffff);u32(p+4,4);p[16]=IWL_SURVEY_AUX_ID;p[35]=4;count=48;break;
  /* All TIDs disabled; no ordinary transmit ring or FIFO is enabled. */
 case IWL_SURVEY_PHY:
  command=PHY;u32(p+4,1);p[16]=1;p[17]=(uint8_t)first_chan(t->channels);
  if(!p[17])return 0;
  u32(p+24,(t->board.rx_ant<<1)|(1u<<10)|(1u<<12));count=36;break;
 case IWL_SURVEY_CONFIG:
  command=CONFIG;g=SCAN_GROUP;count=config(t,p);break;
 case IWL_SURVEY_REQUEST:
  command=REQUEST;g=SCAN_GROUP;
  if(!iwl8265_scan_build(t->profile,&t->board,IWL_SCAN_READY,t->channels,t->policy,SCAN_UID,0,&t->request)||
     !iwl8265_scan_survey_start(&t->survey,&t->request)||
     !iwl8265_scan_rx_begin(&t->rx,t->epoch,&t->survey))return 0;
  for(unsigned i=0;i<sizeof t->request.bytes;i++)p[i]=t->request.bytes[i];
  count=sizeof t->request.bytes;break;
 default:return 0;
 }
 if(!count)return 0;
 *op=t->op=command;*group=t->group=g;*n=count;t->pending=1;
 return 1;
}
static int fail(struct iwl8265_survey_transport*t){
 iwl8265_survey_wipe(t);return 0;
}
int iwl8265_survey_ack(struct iwl8265_survey_transport*t,unsigned op,unsigned group,const void*data,size_t n){
 if(!t||!t->pending)return 0;
 if(t->op!=op||t->group!=group)return fail(t);
 if(t->step==IWL_SURVEY_MCC){
  uint64_t map=0;
  if(!iwl8265_scan_mcc_read(data,n,&map))return fail(t);
  t->channels=map&t->policy&t->board.rx20;
  if(!t->channels){t->pending=0;t->step=IWL_SURVEY_FAILED;return 1;}
 }else if(t->step==IWL_SURVEY_AUX){
  if(n!=4||!data)return fail(t);
  if((le32(data)&0xffu)!=1){t->pending=0;t->step=IWL_SURVEY_FAILED;return 1;}
 }else if(n)return fail(t);
 t->pending=0;
 if(t->step==IWL_SURVEY_REQUEST){
  t->step=t->early_complete?IWL_SURVEY_READY:IWL_SURVEY_LISTEN;
 }else t->step++;
 return 1;
}
int iwl8265_survey_page(struct iwl8265_survey_transport*t,const void*page,size_t n){
 if(!t)return 0;
 if(t->step!=IWL_SURVEY_REQUEST&&t->step!=IWL_SURVEY_LISTEN)return 1;
 if(t->early_complete)return 1;
 if(!page||n!=IWL_RX_PAGE)return fail(t);
 const uint8_t*p=page;
 /* Validate the entire packed FH page, then feed each individual
    packet in actual order to the receive and completion paths. */
 for(size_t i=0;i<n;){
  const uint32_t tag=le32(p+i);
  if(tag==0x55550000u)break;
  const size_t count=tag&0x3fffu;
  if((tag&0x3f0000u)||count<4||count>n-i-4)return fail(t);
  i+=(count+4+63u)&~63u;
 }
 for(size_t i=0;i<n;){
  const uint32_t tag=le32(p+i);
  if(tag==0x55550000u)break;
  const size_t count=tag&0x3fffu;
  const uint8_t *hdr=p+i+4;
  (void)iwl8265_scan_rx_frame(&t->rx,t->epoch,&t->survey,hdr,count);
  if(hdr[0]==COMPLETE&&hdr[1]<=SCAN_GROUP&&(le16(hdr+2)&0x8000u)){
   const int done=iwl8265_scan_survey_complete(&t->survey,hdr+4,count-4);
   if(done<0)return fail(t);
   if(done>0){
    if(t->pending)t->early_complete=1;
    else t->step=IWL_SURVEY_READY;
    return 1;
   }
  }
  i+=(count+4+63u)&~63u;
 }
 return 1;
}
int iwl8265_survey_present(const struct iwl8265_survey_transport*t,struct iwl_survey_view*v){
 if(!v)return 0;
 *v=(struct iwl_survey_view){0};
 if(!t||t->step!=IWL_SURVEY_READY||t->pending||t->survey.phase!=IWL_SCAN_DONE||
    t->survey.count>IWL_SCAN_NETWORK_LIMIT)return 0;
 for(unsigned i=0;i<t->survey.count&&v->count<IWL_SURVEY_LIMIT;i++){
  const struct iwl8265_scan_beacon*b=t->survey.entries+i;
  if(!b->ssid_len||b->ssid_len>32)continue;
  char *n=v->name[v->count++];
  for(unsigned j=0;j<b->ssid_len;j++)n[j]=(char)(b->ssid[j]>=32&&b->ssid[j]<=126?b->ssid[j]:'?');
 }
 return 1;
}
