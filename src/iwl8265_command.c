#include "iwl8265_command.h"
#include "iwl8265_rx.h"

static uint32_t le32(const uint8_t*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void put32(uint8_t*p,uint32_t v){
 for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));
}
static int disjoint(const void*a,size_t n,const void*b,size_t m){
 const uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
 return n<=UINTPTR_MAX-x&&m<=UINTPTR_MAX-y&&(x+n<=y||y+m<=x);
}
void iwl8265_command_abort(struct iwl8265_command*q){
 if(q){
  q->state=IWL_CMD_FAILED;iwl8265_nvm_abort(&q->nvm);
#ifdef VORAMNIA_8265_CAL_LAB
  iwl8265_cal_discard(q->cal);
#endif
 }
}
int iwl8265_command_begin(struct iwl8265_command*q,unsigned image,const struct iwl8265_fw_profile*profile,
 const void*alive,size_t alen,uint32_t prph_scd,uint32_t sram_start,uint32_t sram_end,
 void*arena,size_t an,uint64_t bus,void*nvm,size_t nn){
 if(!q||(arena&&!disjoint(arena,an,q,sizeof(*q)))||
    (nvm&&!disjoint(nvm,nn,q,sizeof(*q)))||
    (alive&&!disjoint(alive,alen,q,sizeof(*q)))||
    (profile&&!disjoint(profile,sizeof(*profile),q,sizeof(*q))))return 0;
 *q=(struct iwl8265_command){0};
 const uint8_t *wire=alive;
 if(iwl8265_rx_alive(alive,alen)!=IWL8265_ALIVE_OK||!arena||an!=IWL_CMD_ARENA_BYTES||
    !nvm||nn<IWL_NVM_LIMIT||!bus||((bus|(uintptr_t)arena)&4095u)||
    bus>(1ull<<36)-IWL_CMD_ARENA_BYTES||
    !disjoint(arena,an,nvm,IWL_NVM_LIMIT)||!disjoint(arena,an,alive,alen)||
    !profile||!disjoint(arena,an,profile,sizeof(*profile)))return 0;
 /* Offset 48: FH prefix + ALIVE header + first LMAC debug scheduler
    pointer. ALIVE itself is never a license to write device SRAM. */
 const uint32_t scd=le32(wire+48);
 if(le16(wire+10)||!scd||(scd&3u)||scd!=prph_scd||scd<sram_start||scd>=sram_end||
    IWL_CMD_SCD_END>sram_end-scd||
    !iwl8265_nvm_begin(&q->nvm,image,IWL8265_ALIVE_OK,profile,nvm,nn))return 0;
 q->arena=arena;q->bus=bus;q->scheduler_sram=scd;q->ring_base_units=(uint32_t)(bus>>8);
 for(size_t i=0;i<an;i++)q->arena[i]=0;
 q->state=IWL_CMD_IDLE;
 return 1;
}
#ifdef VORAMNIA_8265_CAL_LAB
enum { RADIO_ANT=0x98, RADIO_PHY=0x6a, RADIO_RECORD=0x6b, RADIO_DONE=0x04 };
int iwl8265_command_calibrate(struct iwl8265_command*q,struct iwl8265_calibration*c){
 if(!q||!c||q->state!=IWL_CMD_DONE||!q->nvm.complete||q->cal||
    c->phase!=IWL_CAL_INIT_ANT||c->pending||c->ticket||!c->epoch||
    !disjoint(c,sizeof(*c),q,sizeof(*q))||
    !disjoint(c,sizeof(*c),q->arena,IWL_CMD_ARENA_BYTES)||
    !disjoint(c,sizeof(*c),q->nvm.bytes,IWL_NVM_LIMIT))return 0;
 q->cal=c;q->state=IWL_CMD_IDLE;return 1;
}
static unsigned radio_stage(struct iwl8265_command*q,uint8_t*wire,unsigned slot){
 struct iwl_cal_command out;
 const enum iwl_cal_phase phase=q->cal->phase;
 if((phase!=IWL_CAL_INIT_ANT&&phase!=IWL_CAL_INIT_PHY)||!iwl8265_cal_next(q->cal,&out)||
    (phase==IWL_CAL_INIT_ANT&&(out.opcode!=RADIO_ANT||out.bytes!=4))||
    (phase==IWL_CAL_INIT_PHY&&(out.opcode!=RADIO_PHY||out.bytes!=12)))return 0;
 q->cal_ticket=out.ticket;q->cal_op=out.opcode;q->cal_len=(uint8_t)out.bytes;
 wire[0]=q->cal_op;wire[1]=0;wire[2]=(uint8_t)slot;wire[3]=0;
 for(unsigned j=0;j<q->cal_len;j++)wire[j+4]=q->cal_payload[j]=out.payload[j];
 return 4u+q->cal_len;
}
#endif
int iwl8265_command_stage(struct iwl8265_command*q){
 if(!q||q->state!=IWL_CMD_IDLE)return 0;
 const unsigned slot=q->producer;
 if(slot>=IWL_CMD_LIMIT){iwl8265_command_abort(q);return 0;}
 const size_t offset=IWL_CMD_RING_BYTES+slot*IWL_CMD_STRIDE;
 uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 unsigned bytes=IWL_NVM_WIRE;
#ifdef VORAMNIA_8265_CAL_LAB
 if(q->cal){
  bytes=radio_stage(q,cmd,slot);
  if(!bytes){iwl8265_command_abort(q);return 0;}
 }else
#endif
 if(q->nvm.index!=slot||!iwl8265_nvm_next(&q->nvm,cmd)){iwl8265_command_abort(q);return 0;}
 const uint64_t dma=q->bus+offset;
 /* One exact, bounded little-endian descriptor on the INIT ring. */
 put32(tfd+4,(uint32_t)dma);
 tfd[8]=(uint8_t)(((bytes&15u)<<4)|(dma>>32));
 tfd[9]=(uint8_t)(bytes>>4);
 tfd[3]=1;
 q->state=IWL_CMD_STAGED;
 return 1;
}
int iwl8265_command_post(struct iwl8265_command*q,uint32_t*doorbell){
 if(!q||!doorbell||q->state!=IWL_CMD_STAGED)return 0;
 const unsigned slot=q->producer;
 if(slot>=IWL_CMD_LIMIT)goto invalid;
 const size_t offset=IWL_CMD_RING_BYTES+slot*IWL_CMD_STRIDE;
 const uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 const uint64_t dma=q->bus+offset;
 unsigned bytes=IWL_NVM_WIRE;
 if(cmd[1]||le16(cmd+2)!=slot)goto invalid;
#ifdef VORAMNIA_8265_CAL_LAB
 if(q->cal){
  if(!q->cal->pending||q->cal_ticket!=q->cal->ticket||cmd[0]!=q->cal_op||
     !((q->cal_op==RADIO_ANT&&q->cal_len==4&&q->cal->phase==IWL_CAL_INIT_ANT)||
       (q->cal_op==RADIO_PHY&&q->cal_len==12&&q->cal->phase==IWL_CAL_COLLECT)))goto invalid;
  for(unsigned j=0;j<q->cal_len;j++)if(cmd[j+4]!=q->cal_payload[j])goto invalid;
  bytes=4u+q->cal_len;
 }else
#endif
 {
  if(q->nvm.current>=IWL_NVM_SECTIONS||!q->nvm.pending)goto invalid;
  const struct iwl_nvm_section*section=q->nvm.sections+q->nvm.current;
  if(cmd[0]!=0x88||cmd[4]||cmd[5]||le16(cmd+6)!=section->kind||
     le16(cmd+8)!=section->length||le16(cmd+10)!=q->nvm.requested)goto invalid;
 }
 if(tfd[0]||tfd[1]||tfd[2]||tfd[3]!=1||le32(tfd+4)!=(uint32_t)dma||
    le16(tfd+8)!=((bytes<<4)|(dma>>32)))goto invalid;
 for(unsigned i=10;i<IWL_CMD_TFD_BYTES;i++)if(tfd[i])goto invalid;
 /* Queue ID 0 in bits 12:8; index bits 7:0. No wrap in this epoch. */
 *doorbell=++q->producer;
 q->state=IWL_CMD_PENDING;
 return 1;
invalid:
 iwl8265_command_abort(q);return 0;
}
#ifdef VORAMNIA_8265_CAL_LAB
static enum iwl_nvm_result radio_reply(struct iwl8265_command*q,const uint8_t*p,size_t n){
 if(!p||n<8)return IWL_NVM_IGNORE;
 const unsigned seq=le16(p+6);
 if(seq&0x8000u){
  if(p[5]||(p[4]!=RADIO_RECORD&&p[4]!=RADIO_DONE))return IWL_NVM_IGNORE;
  if(iwl8265_cal_note(q->cal,q->cal->epoch,p[4],p+8,n-8)<0)goto bad;
  if(q->cal->phase==IWL_CAL_SEALED){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
  return IWL_NVM_IGNORE;
 }
 if(q->state!=IWL_CMD_PENDING||!q->producer||seq!=q->producer-1)return IWL_NVM_IGNORE;
 /* The pinned API-36 INIT requests use an empty, solicited completion;
    a data payload, wrong opcode or foreign group cannot retire a slot. */
 if(n!=8||p[4]!=q->cal_op||p[5]||
    !iwl8265_cal_ack(q->cal,q->cal->epoch,q->cal_ticket,1))goto bad;
 if(q->cal->phase==IWL_CAL_SEALED){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
 q->state=q->cal->phase==IWL_CAL_INIT_PHY?IWL_CMD_IDLE:IWL_CMD_CAL_WAIT;
 return IWL_NVM_ACCEPTED;
bad:
 iwl8265_command_abort(q);return IWL_NVM_ERROR;
}
#endif
enum iwl_nvm_result iwl8265_command_reply(struct iwl8265_command*q,const void*wire,size_t len){
 if(!q)return IWL_NVM_IGNORE;
#ifdef VORAMNIA_8265_CAL_LAB
 if(q->cal&&(q->state==IWL_CMD_PENDING||q->state==IWL_CMD_CAL_WAIT)){
  const uint8_t*p=wire;
  if(p&&len>=8&&(le32(p)&0x3fffu)!=len-4){
   iwl8265_command_abort(q);return IWL_NVM_ERROR;
  }
  return radio_reply(q,p,len);
 }
#endif
 if(q->state!=IWL_CMD_PENDING)return IWL_NVM_IGNORE;
 enum iwl_nvm_result result=iwl8265_nvm_receive(&q->nvm,wire,len);
 if(result==IWL_NVM_ACCEPTED)q->state=IWL_CMD_IDLE;
 else if(result==IWL_NVM_COMPLETE)q->state=IWL_CMD_DONE;
 else if(result==IWL_NVM_ERROR)iwl8265_command_abort(q);
 return result;
}
/* Dispatch only after the snapshot exposes the whole page. Continue
 * through subsequent packets so a malformed tail cannot look successful. */
enum iwl_nvm_result iwl8265_command_rx_page(struct iwl8265_command*q,const void*page,size_t n){
 if(!q||(q->state!=IWL_CMD_PENDING&&q->state!=IWL_CMD_CAL_WAIT))return IWL_NVM_IGNORE;
 if(!page||n!=IWL_RX_PAGE){iwl8265_command_abort(q);return IWL_NVM_ERROR;}
 const uint8_t*p=page;
 enum iwl_nvm_result result=IWL_NVM_IGNORE;
 for(size_t at=0;at<n;){
  const uint32_t tag=le32(p+at);
  if(tag==0x55550000u)return result;
  const unsigned len=tag&0x3fffu;
  if((tag&0x3f0000u)||len<4||len>n-at-4){iwl8265_command_abort(q);return IWL_NVM_ERROR;}
  const enum iwl_nvm_result r=iwl8265_command_reply(q,p+at,len+4u);
  if(r==IWL_NVM_ERROR)return r;
  if(r!=IWL_NVM_IGNORE)result=r;
  at+=(len+4u+63u)&~63u; /* RX frame alignment; IWL_RX_PAGE is a multiple. */
 }
 return result;
}
