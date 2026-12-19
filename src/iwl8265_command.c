#include "iwl8265_command.h"
#include "iwl8265_rx.h"
#ifdef VORAMNIA_8265_RUNTIME_LAB
#include "update_manifest.h"
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
#include "iwl8265_join_transport.h"
#endif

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
#ifdef VORAMNIA_8265_RUNTIME_LAB
  iwl8265_paging_abort(q->pager);
#ifdef VORAMNIA_8265_SURVEY_LAB
  iwl8265_survey_wipe(q->survey);
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
  iwl8265_join_wipe(q->join);
#endif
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
 const int runtime=image==IWL8265_RUNTIME;
#ifndef VORAMNIA_8265_RUNTIME_LAB
 if(runtime)return 0;
#endif
 const unsigned stride=runtime?IWL_CMD_RT_STRIDE:IWL_CMD_STRIDE;
 const size_t need=runtime?IWL_CMD_RT_BYTES:IWL_CMD_ARENA_BYTES;
 if(iwl8265_rx_alive(alive,alen)!=IWL8265_ALIVE_OK||!arena||an!=need||
    (!runtime&&(!nvm||nn<IWL_NVM_LIMIT))||(runtime&&(nvm||nn))||
    !bus||((bus|(uintptr_t)arena)&4095u)||bus>(1ull<<36)-need||
    (!runtime&&!disjoint(arena,an,nvm,IWL_NVM_LIMIT))||!disjoint(arena,an,alive,alen)||
    !profile||!disjoint(arena,an,profile,sizeof(*profile)))return 0;
 /* Offset 48: FH prefix + ALIVE header + first LMAC debug scheduler
    pointer. ALIVE itself is never a license to write device SRAM. */
 const uint32_t scd=le32(wire+48);
 if(le16(wire+10)||!scd||(scd&3u)||scd!=prph_scd||scd<sram_start||scd>=sram_end||
    IWL_CMD_SCD_END>sram_end-scd||
    (runtime?(!profile->dqa||profile->command_queue||profile->paging_abi!=1):
     !iwl8265_nvm_begin(&q->nvm,image,IWL8265_ALIVE_OK,profile,nvm,nn)))return 0;
 q->arena_bytes=an;q->stride=stride;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 q->runtime=(uint8_t)runtime;
#endif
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
#ifdef VORAMNIA_8265_RUNTIME_LAB
#define RUNTIME_PAGING 0x4fu
#define RUNTIME_REPLAY 0x6cu
int iwl8265_command_runtime(struct iwl8265_command*q,struct iwl8265_pager*p,
 struct iwl8265_calibration*c,uint64_t adapter,uint64_t epoch,unsigned flags){
 if(!q||!q->runtime||q->state!=IWL_CMD_IDLE||q->producer||q->pager||q->cal||!c||!p||
    flags!=IWL_CAL_RUNTIME_OK||c->phase!=IWL_CAL_SEALED||c->pending||
    !adapter||c->adapter!=adapter||epoch<=c->epoch||p->phase!=IWL_PG_STAGED||
    p->adapter!=adapter||p->epoch!=epoch||
    !disjoint(c,sizeof(*c),q->arena,q->arena_bytes)||
    !disjoint(c,sizeof(*c),q,sizeof(*q)))return 0;
 q->adapter=adapter;q->epoch=epoch;q->pager=p;q->cal=c;
 return 1;
}
#ifdef VORAMNIA_8265_SURVEY_LAB
int iwl8265_command_survey(struct iwl8265_command*q,struct iwl8265_survey_transport*t){
 if(!q||!q->runtime||q->survey||q->state!=IWL_CMD_DONE||!t||t->step!=IWL_SURVEY_DQA||
    t->pending||t->epoch!=q->epoch||q->producer>IWL_CMD_LIMIT-6||
    !q->cal||q->cal->phase!=IWL_CAL_READY||!iwl8265_paging_ready(q->pager,q->adapter,q->epoch)||
    !disjoint(t,sizeof(*t),q->arena,q->arena_bytes))return 0;
 q->survey=t;q->state=IWL_CMD_IDLE;return 1;
}
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
int iwl8265_command_join(struct iwl8265_command*q,struct iwl8265_join_transport*j){
 if(!q||!q->runtime||!q->survey||q->join||q->state!=IWL_CMD_DONE||!j||
    j->step!=IWL_JOIN_MAC_CTX||j->pending||j->epoch!=q->epoch||
    q->survey->step!=IWL_SURVEY_READY||q->producer>IWL_CMD_LIMIT-10||
    !q->cal||q->cal->phase!=IWL_CAL_READY||!iwl8265_paging_ready(q->pager,q->adapter,q->epoch)||
    !disjoint(j,sizeof(*j),q->arena,q->arena_bytes))return 0;
 q->join=j;q->state=IWL_CMD_IDLE;return 1;
}
static unsigned stage_join(struct iwl8265_command*q,uint8_t*wire){
 unsigned n=0;
 if(!iwl8265_join_build_command(q->join,wire+4,q->stride-4,wire,wire+1,&n))return 0;
 return n+4;
}
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
static unsigned stage_survey(struct iwl8265_command*q,uint8_t*wire){
 unsigned n=0;
 if(!iwl8265_survey_build(q->survey,wire+8,q->stride-8,wire,wire+1,&n))return 0;
 if(wire[1]){
  wire[4]=(uint8_t)n;wire[5]=(uint8_t)(n>>8);wire[6]=wire[7]=0;
  return n+8;
 }
 for(unsigned i=0;i<n;i++)wire[4+i]=wire[8+i];
 return n+4;
}
#endif
static unsigned stage_runtime(struct iwl8265_command*q,uint8_t*wire,unsigned slot){
 if(!q->pager||!q->cal)return 0;
 unsigned payload=0;
 wire[2]=(uint8_t)slot;wire[3]=0;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join){
  payload=stage_join(q,wire);
  if(!payload)return 0;
 }else
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(q->survey){
  payload=stage_survey(q,wire);
  if(!payload)return 0;
 }else
#endif
 if(!slot){
  if(!iwl8265_paging_payload(q->pager,q->adapter,q->epoch,1,wire+8))return 0;
  wire[0]=RUNTIME_PAGING;wire[1]=1;
  wire[4]=(uint8_t)IWL_PG_CMD_BYTES;wire[5]=wire[6]=wire[7]=0;
  payload=IWL_PG_CMD_BYTES+8;
 }else{
  struct iwl_cal_command out;
  if(!iwl8265_paging_ready(q->pager,q->adapter,q->epoch)||
     !iwl8265_cal_next(q->cal,&out)||
     !((out.opcode==RADIO_ANT&&out.bytes==4)||
       (out.opcode==RUNTIME_REPLAY&&out.bytes>=5&&out.bytes<=IWL_CAL_MAX_RECORD+4)||
       (out.opcode==RADIO_PHY&&out.bytes==12)))return 0;
  wire[0]=out.opcode;wire[1]=0;
  for(unsigned j=0;j<out.bytes;j++)wire[4+j]=out.payload[j];
  q->cal_ticket=out.ticket;payload=out.bytes+4;
 }
 q->op=wire[0];q->group=wire[1];q->runtime_bytes=(uint16_t)payload;
 update_sha256(wire,payload,q->runtime_hash);
 return payload;
}
static int verify_runtime(const struct iwl8265_command*q,const uint8_t*buf){
 uint8_t digest[32];unsigned different=0;
 if(!q->runtime_bytes||q->runtime_bytes>q->stride)return 0;
 update_sha256(buf,q->runtime_bytes,digest);
 for(unsigned i=0;i<32;i++)different|=digest[i]^q->runtime_hash[i];
 return !different;
}
#endif
int iwl8265_command_stage(struct iwl8265_command*q){
 if(!q||q->state!=IWL_CMD_IDLE)return 0;
 const unsigned slot=q->producer;
 if(slot>=IWL_CMD_LIMIT){iwl8265_command_abort(q);return 0;}
 const size_t offset=IWL_CMD_RING_BYTES+slot*q->stride;
 uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 unsigned bytes=IWL_NVM_WIRE;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(q->runtime){
  bytes=stage_runtime(q,cmd,slot);
  if(!bytes){iwl8265_command_abort(q);return 0;}
 }else
#endif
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
 const size_t offset=IWL_CMD_RING_BYTES+slot*q->stride;
 const uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 const uint64_t dma=q->bus+offset;
 unsigned bytes=IWL_NVM_WIRE;
 if(le16(cmd+2)!=slot)goto invalid;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(q->runtime){
  if(!verify_runtime(q,cmd))goto invalid;
  bytes=q->runtime_bytes;
 }else
#endif
#ifdef VORAMNIA_8265_CAL_LAB
 if(q->cal){
  if(cmd[1]||!q->cal->pending||q->cal_ticket!=q->cal->ticket||cmd[0]!=q->cal_op||
     !((q->cal_op==RADIO_ANT&&q->cal_len==4&&q->cal->phase==IWL_CAL_INIT_ANT)||
       (q->cal_op==RADIO_PHY&&q->cal_len==12&&q->cal->phase==IWL_CAL_COLLECT)))goto invalid;
  for(unsigned j=0;j<q->cal_len;j++)if(cmd[j+4]!=q->cal_payload[j])goto invalid;
  bytes=4u+q->cal_len;
 }else
#endif
 {
  if(cmd[1]||q->nvm.current>=IWL_NVM_SECTIONS||!q->nvm.pending)goto invalid;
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
#ifdef VORAMNIA_8265_RUNTIME_LAB
static enum iwl_nvm_result runtime_reply(struct iwl8265_command*q,const uint8_t*p,size_t n){
 if(!p||n<8||q->state!=IWL_CMD_PENDING||!q->producer||le16(p+6)!=q->producer-1)return IWL_NVM_IGNORE;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join){
  if((le32(p)&0x3fffu)!=n-4)goto bad;
  if(!iwl8265_join_ack(q->join,p[4],p[5],p+8,n-8)&&q->join->step!=IWL_JOIN_FAILED)goto bad;
  if(q->join->step==IWL_JOIN_DONE||q->join->step==IWL_JOIN_FAILED){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
  q->state=IWL_CMD_IDLE;return IWL_NVM_ACCEPTED;
 }
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(q->survey){
  if((le32(p)&0x3fffu)!=n-4||p[4]!=q->op||p[5]!=q->group||
     !iwl8265_survey_ack(q->survey,p[4],p[5],p+8,n-8))goto bad;
  if(q->survey->step==IWL_SURVEY_READY||q->survey->step==IWL_SURVEY_FAILED){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
  q->state=q->survey->step==IWL_SURVEY_LISTEN?IWL_CMD_CAL_WAIT:IWL_CMD_IDLE;
  return IWL_NVM_ACCEPTED;
 }
#endif
 if(n!=8||(le32(p)&0x3fffu)!=4||p[4]!=q->op||p[5]!=q->group)goto bad;
 if(q->op==RUNTIME_PAGING){
  if(q->producer!=1||!iwl8265_paging_ack(q->pager,q->adapter,q->epoch,1)||
     !iwl8265_cal_runtime(q->cal,q->pager,q->adapter,q->epoch,IWL_CAL_RUNTIME_OK))goto bad;
 }else if(!iwl8265_cal_ack(q->cal,q->epoch,q->cal_ticket,1))goto bad;
 if(q->cal->phase==IWL_CAL_READY){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
 q->state=IWL_CMD_IDLE;return IWL_NVM_ACCEPTED;
bad:
 iwl8265_command_abort(q);return IWL_NVM_ERROR;
}
#endif
enum iwl_nvm_result iwl8265_command_reply(struct iwl8265_command*q,const void*wire,size_t len){
 if(!q)return IWL_NVM_IGNORE;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(q->runtime)return runtime_reply(q,wire,len);
#endif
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
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(q->survey){
  if(!iwl8265_survey_page(q->survey,page,n)){iwl8265_command_abort(q);return IWL_NVM_ERROR;}
  if(q->survey->step==IWL_SURVEY_READY){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
 }
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join&&q->state==IWL_CMD_CAL_WAIT){
  if(!iwl8265_join_page(q->join,page,n)){iwl8265_command_abort(q);return IWL_NVM_ERROR;}
  if(q->join->step==IWL_JOIN_DONE||q->join->step==IWL_JOIN_FAILED){q->state=IWL_CMD_DONE;return IWL_NVM_COMPLETE;}
 }
#endif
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
