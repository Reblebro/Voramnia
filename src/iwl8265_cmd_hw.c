#include "iwl8265_cmd_hw.h"

/* 8265 legacy (not TFH/RFH) register addresses. Only command queue 0
 * and its FIFO/channel 7 are in scope. No ordinary data TX queue. */
enum {
 SCD_SRAM=0xa02c00,SCD_DRAM=0xa02c08,SCD_FACT=0xa02c10,SCD_ACTIVE=0xa02c14,
 SCD_WR0=0xa02c18,SCD_RD0=0xa02c68,SCD_CHAIN=0xa02ce8,
 SCD_STATUS0=0xa02d0c,SCD_GP=0xa02da8,SCD_CHAIN_EXT=0xa02e44,
 SCD_AGGR=0xa02e48,SCD_ENABLE=0xa02e54,
 TX_BASE0=0x19d0,TX_DMA0=0x1d00,TX_DMA7=0x1de0,TX_IDLE=0x1eb0,
 RX_PTR=0x1bc8,TX_KICK=0x460,
 FIFO_BIT=1u<<7,TX_ON=0x80000008u,TX_BITS=3u<<30,
 Q0_ACTIVE=0x1fu,Q0_STATUS_WRITE_MASK=0x017f0000u,Q0_DEACTIVATE=1u<<19
};
#define TX7_IDLE UINT32_C(0x80800000)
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
 for(unsigned n=0;n<8;n++)
  if(!is(q,IWL_CMD_MMIO,TX_DMA0+32*n,n==7?UINT32_MAX:TX_BITS,n==7&&on?TX_ON:0))return 0;
 return 1;
}
static int active(const struct iwl8265_cmd_hw*q){
 return owns(q)&&is(q,IWL_CMD_PRPH,SCD_SRAM,UINT32_MAX,q->cmd->scheduler_sram)&&
        is(q,IWL_CMD_PRPH,SCD_DRAM,UINT32_MAX,(uint32_t)(q->bc_bus>>10))&&
        is(q,IWL_CMD_MMIO,TX_BASE0,UINT32_MAX,q->cmd->ring_base_units)&&
        is(q,IWL_CMD_PRPH,SCD_FACT,UINT32_MAX,FIFO_BIT)&&
        is(q,IWL_CMD_PRPH,SCD_ENABLE,UINT32_MAX,1)&&
        is(q,IWL_CMD_PRPH,SCD_ACTIVE,~1u,0)&&
        is(q,IWL_CMD_PRPH,SCD_STATUS0,0x1f,Q0_ACTIVE)&&tx_masks(q,1);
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
 for(unsigned i=0;i<=100;i++){
  if(!owns(q))return refuse(q);
  uint32_t v=0;
  if(!get(q,IWL_CMD_MMIO,TX_IDLE,&v))return refuse(q);
  if((v&TX7_IDLE)==TX7_IDLE){
   if(!tx_masks(q,0)||!release(q)||!owns(q))return refuse(q);
   if(q->cmd->state!=IWL_CMD_DONE)iwl8265_init_rx_abort(q->rx);
   q->phase=IWL_CMD_HW_QUIET;return 1;
  }
  if(i==100||q->io->delay(q->io->ctx,10)!=1)return refuse(q);
 }
 return refuse(q);
}
