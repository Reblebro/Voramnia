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
 if(q){q->state=IWL_CMD_FAILED;iwl8265_nvm_abort(&q->nvm);}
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
int iwl8265_command_stage(struct iwl8265_command*q){
 if(!q||q->state!=IWL_CMD_IDLE)return 0;
 const unsigned slot=q->producer;
 if(slot>=IWL_CMD_LIMIT||q->nvm.index!=slot){iwl8265_command_abort(q);return 0;}
 const size_t offset=IWL_CMD_RING_BYTES+slot*IWL_CMD_STRIDE;
 uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 if(!iwl8265_nvm_next(&q->nvm,cmd)){iwl8265_command_abort(q);return 0;}
 const uint64_t dma=q->bus+offset;
 /* Legacy 8265: one contiguous TB, 36-bit bus address, 12-bit length.
    The 12-byte narrow NVM request fits entirely in this first buffer. */
 put32(tfd+4,(uint32_t)dma);
 tfd[8]=(uint8_t)(((IWL_NVM_WIRE&15u)<<4)|(dma>>32));
 tfd[9]=(uint8_t)(IWL_NVM_WIRE>>4);
 tfd[3]=1;
 q->state=IWL_CMD_STAGED;
 return 1;
}
int iwl8265_command_post(struct iwl8265_command*q,uint32_t*doorbell){
 if(!q||!doorbell||q->state!=IWL_CMD_STAGED)return 0;
 const unsigned slot=q->producer;
 if(slot>=IWL_CMD_LIMIT||q->nvm.current>=IWL_NVM_SECTIONS||!q->nvm.pending){
  iwl8265_command_abort(q);return 0;
 }
 const size_t offset=IWL_CMD_RING_BYTES+slot*IWL_CMD_STRIDE;
 const uint8_t*cmd=q->arena+offset,*tfd=q->arena+slot*IWL_CMD_TFD_BYTES;
 const uint64_t dma=q->bus+offset;
 const struct iwl_nvm_section*section=q->nvm.sections+q->nvm.current;
 if(tfd[0]||tfd[1]||tfd[2]||tfd[3]!=1||le32(tfd+4)!=(uint32_t)dma||
    le16(tfd+8)!=((IWL_NVM_WIRE<<4)|(dma>>32))||
    cmd[0]!=0x88||cmd[1]||le16(cmd+2)!=slot||cmd[4]||cmd[5]||
    le16(cmd+6)!=section->kind||le16(cmd+8)!=section->length||
    le16(cmd+10)!=q->nvm.requested){
  iwl8265_command_abort(q);return 0;
 }
 for(unsigned i=10;i<IWL_CMD_TFD_BYTES;i++)if(tfd[i]){
  iwl8265_command_abort(q);return 0;
 }
 /* Queue ID 0 in bits 12:8; index bits 7:0. No wrap in this epoch. */
 *doorbell=++q->producer;
 q->state=IWL_CMD_PENDING;
 return 1;
}
enum iwl_nvm_result iwl8265_command_reply(struct iwl8265_command*q,const void*wire,size_t len){
 if(!q||q->state!=IWL_CMD_PENDING)return IWL_NVM_IGNORE;
 enum iwl_nvm_result result=iwl8265_nvm_receive(&q->nvm,wire,len);
 if(result==IWL_NVM_ACCEPTED)q->state=IWL_CMD_IDLE;
 else if(result==IWL_NVM_COMPLETE)q->state=IWL_CMD_DONE;
 else if(result==IWL_NVM_ERROR)iwl8265_command_abort(q);
 return result;
}
/* Dispatch only after the snapshot exposes the whole page. Continue
 * through subsequent packets so a malformed tail cannot look successful. */
enum iwl_nvm_result iwl8265_command_rx_page(struct iwl8265_command*q,const void*page,size_t n){
 if(!q||q->state!=IWL_CMD_PENDING)return IWL_NVM_IGNORE;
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
