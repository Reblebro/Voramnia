#include "iwl8265_cmd_hw.h"

/* 8265 legacy (not TFH/RFH) register addresses. Only command queue 0
 * and its FIFO/channel 7 are in scope. No ordinary data TX queue. */
enum {
 SCD_SRAM=0xa02c00,SCD_DRAM=0xa02c08,SCD_FACT=0xa02c10,SCD_ACTIVE=0xa02c14,
 SCD_WR0=0xa02c18,SCD_RD0=0xa02c68,SCD_CHAIN=0xa02ce8,
 SCD_STATUS0=0xa02d0c,SCD_GP=0xa02da8,SCD_CHAIN_EXT=0xa02e44,
 SCD_AGGR=0xa02e48,SCD_ENABLE=0xa02e54,
 SCD_WR4=0xa02c28,SCD_WR5=0xa02c2c,SCD_RD4=0xa02c78,SCD_RD5=0xa02c7c,
 TX_BASE0=0x19d0,TX_BASE4=0x19e0,TX_BASE5=0x19e4,
 TX_DMA0=0x1d00,TX_DMA1=0x1d20,TX_DMA3=0x1d60,TX_DMA7=0x1de0,TX_IDLE=0x1eb0,
 RX_PTR=0x1bc8,TX_KICK=0x460,
 FIFO_BIT=1u<<7,TX_ON=0x80000008u,TX_BITS=3u<<30,
 Q0_ACTIVE=0x1fu,Q0_STATUS_WRITE_MASK=0x017f0000u,Q0_DEACTIVATE=1u<<19
};
#define TX7_IDLE UINT32_C(0x80800000)
#define TX1_IDLE UINT32_C(0x02020000)
#define TX3_IDLE UINT32_C(0x08080000)
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
static uint32_t scd_wr(unsigned q){return SCD_WR0+4u*q;}
static uint32_t scd_rd(unsigned q){return SCD_RD0+4u*q;}
static void put16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32b(uint8_t*p,uint32_t v){put16(p,v&65535u);put16(p+2,v>>16);}
#endif
static int apart(uint64_t a,size_t n,uint64_t b,size_t m){
 return n<=UINT64_MAX-a&&m<=UINT64_MAX-b&&(a+n<=b||b+m<=a);
}
static int owns(const struct iwl8265_cmd_hw*q){return q->io->guard(q->io->ctx,q->epoch)==1;}
static int get(const struct iwl8265_cmd_hw*q,enum iwl_cmd_space s,uint32_t a,uint32_t*v){
 return q->held&&owns(q)&&q->io->read(q->io->ctx,s,a,v)==1&&*v!=UINT32_MAX;
}
static int put(const struct iwl8265_cmd_hw*q,enum iwl_cmd_space s,uint32_t a,uint32_t v){
 return q->held&&owns(q)&&q->io->write(q->io->ctx,s,a,v)==1;
}
static int is(const struct iwl8265_cmd_hw*q,enum iwl_cmd_space s,uint32_t a,uint32_t mask,uint32_t v){
 uint32_t now=0;return get(q,s,a,&now)&&(now&mask)==v;
}
static int commit(const struct iwl8265_cmd_hw*q,enum iwl_cmd_space s,uint32_t a,uint32_t v){
 return put(q,s,a,v)&&is(q,s,a,UINT32_MAX,v);
}
static int clear_selected(const struct iwl8265_cmd_hw*q,uint32_t a){
 uint32_t now=0;
 return get(q,IWL_CMD_PRPH,a,&now)&&(!(now&1u)||commit(q,IWL_CMD_PRPH,a,now&~1u));
}
static int hold(struct iwl8265_cmd_hw*q){
 if(q->held||!owns(q)||q->io->hold(q->io->ctx,q->epoch)!=1)return 0;
 q->held=1;return owns(q);
}
static int release(struct iwl8265_cmd_hw*q){
 const int was_held=q->held;
 q->held=0;
 return !was_held||(owns(q)&&q->io->release(q->io->ctx)==1);
}
void iwl8265_cmd_hw_abort(struct iwl8265_cmd_hw*q){
 if(!q||!q->io||q->phase==IWL_CMD_HW_QUIET||q->contained)return;
 q->phase=IWL_CMD_HW_FAILED;
 iwl8265_init_rx_abort(q->rx);
 /* No MAC flag cleanup after containment: the backend must put
    this adapter into quarantine until independently proven reset. */
 q->contained=q->io->contain(q->io->ctx,q->epoch)==1?1u:2u;
 q->held=0;
}
static int refuse(struct iwl8265_cmd_hw*q){iwl8265_cmd_hw_abort(q);return 0;}
static int tx_masks(const struct iwl8265_cmd_hw*q,int on){
 for(unsigned n=0;n<8;n++){
  uint32_t want=0;
  if(n==7)want=on?TX_ON:0;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
  else if(q->join_ready&&(n==1||n==3))want=on?TX_ON:0;
#endif
  if(!is(q,IWL_CMD_MMIO,TX_DMA0+32*n,UINT32_MAX,want))return 0;
 }
 return 1;
}
static int active(const struct iwl8265_cmd_hw*q){
 if(!owns(q)||!is(q,IWL_CMD_PRPH,SCD_SRAM,UINT32_MAX,q->cmd->scheduler_sram)||
    !is(q,IWL_CMD_PRPH,SCD_DRAM,UINT32_MAX,(uint32_t)(q->bc_bus>>10))||
    !is(q,IWL_CMD_MMIO,TX_BASE0,UINT32_MAX,q->cmd->ring_base_units)||
    !is(q,IWL_CMD_PRPH,SCD_FACT,UINT32_MAX,FIFO_BIT)||
    !is(q,IWL_CMD_PRPH,SCD_ENABLE,UINT32_MAX,1)||
    !is(q,IWL_CMD_PRPH,SCD_ACTIVE,~1u,0)||
    !is(q,IWL_CMD_PRPH,SCD_STATUS0,0x1f,Q0_ACTIVE)||!tx_masks(q,1))return 0;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join_ready){
  if(!is(q,IWL_CMD_MMIO,TX_BASE4,UINT32_MAX,(uint32_t)(q->join_ring_bus[0]>>8))||
     !is(q,IWL_CMD_MMIO,TX_BASE5,UINT32_MAX,(uint32_t)(q->join_ring_bus[1]>>8)))return 0;
 }
#endif
 return 1;
}

int iwl8265_cmd_hw_open(struct iwl8265_cmd_hw*q,const struct iwl8265_cmd_hw_io*io,
 struct iwl8265_init_rx*rx,uint64_t epoch,void*bc,size_t nb,uint64_t bus){
 if(!q||!io||!rx||!rx->command||!epoch||!io->guard||!io->hold||!io->release||
    !io->read||!io->write||!io->sync||!io->delay||!io->contain)return 0;
 const struct iwl8265_command*c=rx->command;
 const uintptr_t host=(uintptr_t)bc;
 if(!apart((uintptr_t)q,sizeof(*q),(uintptr_t)c,sizeof(*c))||
    !apart((uintptr_t)q,sizeof(*q),(uintptr_t)rx,sizeof(*rx))||
    !apart((uintptr_t)q,sizeof(*q),(uintptr_t)io,sizeof(*io))||
    !apart((uintptr_t)q,sizeof(*q),(uintptr_t)c->arena,c->arena_bytes)||
    !apart((uintptr_t)q,sizeof(*q),(uintptr_t)rx->memory,IWL_INIT_RX_BYTES)||
    !rx->valid||!rx->posted||rx->posted!=rx->staged||
    c->state!=IWL_CMD_IDLE||c->producer||!c->arena_bytes||!host||!bus||((host|bus)&4095u)||
    nb!=IWL_CMD_BC_BYTES||bus>(1ull<<36)-IWL_CMD_BC_BYTES||
    !apart(bus,nb,c->bus,c->arena_bytes)||!apart(bus,nb,rx->bus,IWL_INIT_RX_BYTES)||
    !apart(host,nb,(uintptr_t)c->arena,c->arena_bytes)||
    !apart(host,nb,(uintptr_t)rx->memory,IWL_INIT_RX_BYTES)||
    !apart(host,nb,(uintptr_t)c->nvm.bytes,IWL_NVM_LIMIT)||
    !apart(host,nb,(uintptr_t)rx,sizeof(*rx))||!apart(host,nb,(uintptr_t)c,sizeof(*c))||
    !apart(host,nb,(uintptr_t)q,sizeof(*q))||!apart(host,nb,(uintptr_t)io,sizeof(*io)))return 0;
 *q=(struct iwl8265_cmd_hw){.io=io,.rx=rx,.cmd=rx->command,.epoch=epoch,.bc_bus=bus};
 if(!hold(q))return refuse(q);
 const uint32_t sram=c->scheduler_sram;
 uint32_t gp=0;
 if(!sram||sram>UINT32_MAX-IWL_CMD_SCD_END||(sram&3u)||
    !is(q,IWL_CMD_PRPH,SCD_SRAM,UINT32_MAX,sram)||
    !is(q,IWL_CMD_PRPH,SCD_FACT,UINT32_MAX,0)||
    !is(q,IWL_CMD_PRPH,SCD_ENABLE,UINT32_MAX,0)||
    !is(q,IWL_CMD_PRPH,SCD_ACTIVE,UINT32_MAX,0)||!tx_masks(q,0)||
    !is(q,IWL_CMD_MMIO,RX_PTR,UINT32_MAX,rx->posted)||
    !get(q,IWL_CMD_PRPH,SCD_GP,&gp))return refuse(q);
 /* Reserve storage for all 31 BC arrays (320 16-bit entries each).
    FIFO mode does not use byte counts, and idle queues never get TFDs. */
 for(size_t i=0;i<nb;i++)((uint8_t*)bc)[i]=0;
 if(io->sync(io->ctx,IWL_CMD_TO_DEVICE)!=1||!owns(q)||
    !commit(q,IWL_CMD_PRPH,SCD_GP,gp|1u)||
    !commit(q,IWL_CMD_PRPH,SCD_CHAIN_EXT,0)||
    !commit(q,IWL_CMD_PRPH,SCD_DRAM,(uint32_t)(bus>>10))||
    !commit(q,IWL_CMD_MMIO,TX_BASE0,c->ring_base_units)||
    !clear_selected(q,SCD_CHAIN)||!clear_selected(q,SCD_AGGR)||
    !put(q,IWL_CMD_PRPH,SCD_STATUS0,Q0_DEACTIVATE)||
    !is(q,IWL_CMD_PRPH,SCD_STATUS0,1u<<3,0)||
    !put(q,IWL_CMD_MMIO,TX_KICK,0)||!is(q,IWL_CMD_PRPH,SCD_WR0,255,0)||
    !commit(q,IWL_CMD_PRPH,SCD_RD0,0)||
    !commit(q,IWL_CMD_SRAM,sram+0x600,0)||!commit(q,IWL_CMD_SRAM,sram+0x604,0x00400040)||
    !put(q,IWL_CMD_PRPH,SCD_STATUS0,Q0_STATUS_WRITE_MASK|Q0_ACTIVE)||!owns(q)||
    !commit(q,IWL_CMD_PRPH,SCD_ENABLE,1)||
    !commit(q,IWL_CMD_MMIO,TX_DMA7,TX_ON)||
    !commit(q,IWL_CMD_PRPH,SCD_FACT,FIFO_BIT)||
    !active(q)||!release(q))return refuse(q);
 q->phase=IWL_CMD_HW_ACTIVE;return 1;
}
static int refill_held(struct iwl8265_cmd_hw*q){
 if(q->rx->next>q->rx->posted)return 0;
 if(q->rx->posted-q->rx->next<=IWL_RX_POST&&q->rx->posted<IWL_INIT_RX_PAGES){
  uint32_t index=0;
  if(!iwl8265_init_rx_stage(q->rx)||q->io->sync(q->io->ctx,IWL_CMD_TO_DEVICE)!=1||
     !iwl8265_init_rx_publish(q->rx,&index)||
     !owns(q)||!commit(q,IWL_CMD_MMIO,RX_PTR,index))return 0;
 }
 return q->rx->next<q->rx->posted;
}
#ifdef VORAMNIA_8265_CAL_LAB
int iwl8265_cmd_hw_refill_cal(struct iwl8265_cmd_hw*q){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE||!q->cmd->cal)return 0;
 if(q->cmd->state==IWL_CMD_DONE)return 1;
 if(q->cmd->state!=IWL_CMD_PENDING&&q->cmd->state!=IWL_CMD_CAL_WAIT)return 0;
 if(q->rx->next<=q->rx->posted&&q->rx->posted-q->rx->next>IWL_RX_POST)return 1;
 if(!hold(q)||!active(q)||!is(q,IWL_CMD_PRPH,SCD_WR0,255,q->cmd->producer)||
    !refill_held(q)||!release(q))return refuse(q);
 return 1;
}
#endif
int iwl8265_cmd_hw_issue(struct iwl8265_cmd_hw*q){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE||q->cmd->state!=IWL_CMD_IDLE)return 0;
 if(!hold(q)||!active(q))return refuse(q);
 if(q->rx->next>q->rx->posted||
    !is(q,IWL_CMD_PRPH,SCD_RD0,255,q->cmd->producer)||
    !is(q,IWL_CMD_PRPH,SCD_WR0,255,q->cmd->producer))return refuse(q);
 if(!refill_held(q))return refuse(q);
 uint32_t kick=0;
 if(q->rx->posted<=q->rx->next||!iwl8265_command_stage(q->cmd)||
    q->io->sync(q->io->ctx,IWL_CMD_TO_DEVICE)!=1||
    !iwl8265_command_post(q->cmd,&kick)||!owns(q)||
    !put(q,IWL_CMD_MMIO,TX_KICK,kick)||
    !is(q,IWL_CMD_PRPH,SCD_WR0,255,kick)||!release(q))return refuse(q);
 return 1;
}
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
int iwl8265_cmd_hw_join_bind(struct iwl8265_cmd_hw*q,struct iwl8265_join_transport*j,
 void*stage,size_t stage_bytes,uint64_t stage_bus){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE||!j||!stage||stage_bytes!=IWL8265_CHUNK_MAX||
    ((uintptr_t)stage&4095u)||(stage_bus&4095u)||stage_bus>(1ull<<36)-stage_bytes||
    q->join||(q->cmd->state!=IWL_CMD_DONE&&q->cmd->state!=IWL_CMD_IDLE)||
    j->step!=IWL_JOIN_MAC_CTX||j->epoch!=q->epoch||
    !apart(stage_bus,stage_bytes,q->cmd->bus,q->cmd->arena_bytes)||
    !apart(stage_bus,stage_bytes,q->rx->bus,IWL_INIT_RX_BYTES)||
    !apart(stage_bus,stage_bytes,q->bc_bus,IWL_CMD_BC_BYTES)||
    !apart((uintptr_t)stage,stage_bytes,(uintptr_t)q->cmd->arena,q->cmd->arena_bytes)||
    !apart((uintptr_t)stage,stage_bytes,(uintptr_t)q->rx->memory,IWL_INIT_RX_BYTES)||
    !apart((uintptr_t)stage,stage_bytes,(uintptr_t)q,sizeof(*q)))return 0;
 q->join=j;
 q->join_ring[0]=(uint8_t*)stage;
 q->join_ring[1]=(uint8_t*)stage+IWL_JOIN_RING_BYTES;
 q->join_frames=(uint8_t*)stage+IWL_JOIN_RING_TOTAL;
 q->join_ring_bus[0]=stage_bus;
 q->join_ring_bus[1]=stage_bus+IWL_JOIN_RING_BYTES;
 q->join_frames_bus=stage_bus+IWL_JOIN_RING_TOTAL;
 for(size_t i=0;i<IWL_JOIN_STAGE_BYTES;i++)((uint8_t*)stage)[i]=0;
 if(!hold(q)||!active(q))return refuse(q);
 if(!commit(q,IWL_CMD_MMIO,TX_BASE4,(uint32_t)(q->join_ring_bus[0]>>8))||
    !commit(q,IWL_CMD_MMIO,TX_BASE5,(uint32_t)(q->join_ring_bus[1]>>8))||
    !commit(q,IWL_CMD_MMIO,TX_DMA1,TX_ON)||
    !commit(q,IWL_CMD_MMIO,TX_DMA3,TX_ON))return refuse(q);
 q->join_ready=1;
 if(!active(q)||!release(q))return refuse(q);
 return 1;
}
int iwl8265_cmd_hw_join_tx(struct iwl8265_cmd_hw*q){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE||!q->join||!q->join_ready||
    q->cmd->state!=IWL_CMD_IDLE)return 0;
 struct iwl_join_tx tx;
 if(!iwl8265_join_next_tx(q->join,&tx)){
  if(q->join->step==IWL_JOIN_DONE){q->cmd->state=IWL_CMD_DONE;return 1;}
  return refuse(q);
 }
 const unsigned qi=tx.queue==5?1u:0u;
 const unsigned qid=tx.queue;
 const unsigned slot=q->join_wr[qi];
 if(slot>=IWL_JOIN_SLOTS||q->join_tx_count>=IWL_JOIN_FRAMES)return refuse(q);
 uint8_t*frame=q->join_frames+(size_t)q->join_tx_count*IWL_JOIN_FRAME_BYTES;
 const uint64_t frame_bus=q->join_frames_bus+(size_t)q->join_tx_count*IWL_JOIN_FRAME_BYTES;
 for(unsigned i=0;i<IWL_JOIN_FRAME_BYTES;i++)frame[i]=0;
 put16(frame,(unsigned)tx.frame_len);
 uint32_t flags=1u<<3; /* ACK */
 if(tx.queue==5)flags|=1u<<13; /* SEQ_CTL for management */
 if(tx.encrypted)flags|=1u<<6; /* PROT_REQUIRE */
 put32b(frame+4,flags);
 frame[16]=0; /* sta_id */
 frame[17]=tx.sec_ctl;
 frame[20]=0; /* key table index */
 put32b(frame+40,0xffffffffu); /* infinite lifetime */
 frame[49]=60;frame[50]=(uint8_t)(tx.queue==5?3:15);frame[51]=tx.tid;
 for(size_t i=0;i<tx.frame_len;i++)frame[56+i]=tx.frame[i];
 const unsigned total=(unsigned)(56+tx.frame_len);
 uint8_t*tfd=q->join_ring[qi]+(size_t)slot*IWL_JOIN_TFD_BYTES;
 for(unsigned i=0;i<IWL_JOIN_TFD_BYTES;i++)tfd[i]=0;
 tfd[3]=1;
 put32b(tfd+4,(uint32_t)frame_bus);
 tfd[8]=(uint8_t)(((total&15u)<<4)|(frame_bus>>32));
 tfd[9]=(uint8_t)(total>>4);
 if(!hold(q)||!active(q))return refuse(q);
 if(!is(q,IWL_CMD_PRPH,scd_wr(qid),255,slot)||
    !is(q,IWL_CMD_PRPH,scd_rd(qid),255,slot)||
    !refill_held(q))return refuse(q);
 if(q->io->sync(q->io->ctx,IWL_CMD_TO_DEVICE)!=1||!owns(q))return refuse(q);
 const uint32_t kick=slot|(qid<<8);
 if(!put(q,IWL_CMD_MMIO,TX_KICK,kick)||
    !is(q,IWL_CMD_PRPH,scd_wr(qid),255,slot+1)||!release(q))return refuse(q);
 q->join_wr[qi]=slot+1;
 q->join_tx_count++;
 q->cmd->state=IWL_CMD_CAL_WAIT;
 return 1;
}
#endif
enum iwl_nvm_result iwl8265_cmd_hw_poll(struct iwl8265_cmd_hw*q){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE)return IWL_NVM_ERROR;
 if(!hold(q)||!active(q)||!is(q,IWL_CMD_PRPH,SCD_WR0,255,q->cmd->producer)||!release(q)||
    q->io->sync(q->io->ctx,IWL_CMD_FROM_DEVICE)!=1||!owns(q)){
  refuse(q);return IWL_NVM_ERROR;
 }
 const enum iwl_nvm_result r=iwl8265_init_rx_drain(q->rx);
 if(r==IWL_NVM_ERROR)refuse(q);
 return r;
}
int iwl8265_cmd_hw_close(struct iwl8265_cmd_hw*q){
 if(!q||q->phase!=IWL_CMD_HW_ACTIVE)return 0;
 if(!hold(q)||!active(q)||!commit(q,IWL_CMD_PRPH,SCD_FACT,0)||
    !commit(q,IWL_CMD_PRPH,SCD_ENABLE,0)||
    !put(q,IWL_CMD_PRPH,SCD_STATUS0,Q0_DEACTIVATE)||
    !is(q,IWL_CMD_PRPH,SCD_STATUS0,1u<<3,0)||
    !commit(q,IWL_CMD_MMIO,TX_DMA7,0))return refuse(q);
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join_ready&&(!commit(q,IWL_CMD_MMIO,TX_DMA1,0)||!commit(q,IWL_CMD_MMIO,TX_DMA3,0)))
  return refuse(q);
#endif
 uint32_t idle_mask=TX7_IDLE;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(q->join_ready)idle_mask|=TX1_IDLE|TX3_IDLE;
#endif
 for(unsigned i=0;i<=100;i++){
  if(!owns(q))return refuse(q);
  uint32_t v=0;
  if(!get(q,IWL_CMD_MMIO,TX_IDLE,&v))return refuse(q);
  if((v&idle_mask)==idle_mask){
   if(!tx_masks(q,0)||!release(q)||!owns(q))return refuse(q);
   if(q->cmd->state!=IWL_CMD_DONE)iwl8265_init_rx_abort(q->rx);
   q->phase=IWL_CMD_HW_QUIET;return 1;
  }
  if(i==100||q->io->delay(q->io->ctx,10)!=1)return refuse(q);
 }
 return refuse(q);
}
