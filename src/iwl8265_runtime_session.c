#include "iwl8265_runtime_session.h"
#include "iwl8265_boot_stream.h"

static int apart(uint64_t a,size_t n,uint64_t b,size_t m){
 return n<=UINT64_MAX-a&&m<=UINT64_MAX-b&&(a+n<=b||b+m<=a);
}
static int windows_ok(const struct iwl8265_runtime_windows*w,const struct iwl8265_init_session*init,
 const struct iwl8265_runtime_session*rt,const void*fw,size_t n){
 struct iwl_boot_window all[4+IWL_PG_WINDOWS]={w->cmd.rx,w->cmd.stage,w->cmd.tx,w->cmd.byte_count};
 const size_t sizes[]={IWL_INIT_RX_BYTES,IWL8265_CHUNK_MAX,IWL_CMD_RT_BYTES,IWL_CMD_BC_BYTES};
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++){
  const struct iwl_pg_dma*d=w->paging+i;
  all[4+i]=(struct iwl_boot_window){d->host,d->bus,d->bytes};
 }
 for(unsigned i=0;i<4+IWL_PG_WINDOWS;i++){
  const struct iwl_boot_window*x=all+i;
  const size_t want=i<4?sizes[i]:i==4?IWL_PG_PAGE:IWL_PG_BLOCK;
  const size_t align=i>4?IWL_PG_BLOCK:IWL_RX_PAGE;
  const uintptr_t h=(uintptr_t)x->host;
  if(!h||!x->bus||x->bytes!=want||((h|x->bus)&(align-1u))||
     x->bus>(1ull<<36)-x->bytes||
     !apart(h,x->bytes,(uintptr_t)init,sizeof(*init))||
     !apart(h,x->bytes,(uintptr_t)rt,sizeof(*rt))||
     !apart(h,x->bytes,(uintptr_t)fw,n))return 0;
  for(unsigned j=0;j<i;j++)
   if(!apart(h,x->bytes,(uintptr_t)all[j].host,all[j].bytes)||
      !apart(x->bus,x->bytes,all[j].bus,all[j].bytes))return 0;
 }
 return 1;
}
struct scheduler_read {const struct iwl8265_init_ops*ops;uint32_t seen;unsigned uncertain;};
static int scheduler(void*ctx,uint32_t*out){
 struct scheduler_read*r=ctx;
 const int v=iwl8265_cmd_bar_read_scheduler(r->ops->bar,r->ops->epoch,&r->seen);
 if(v<0)r->uncertain=1;
 if(v!=1||(r->ops->sram_allowed&&!r->ops->sram_allowed(r->seen)))return 0;
 *out=r->seen;return 1;
}
#ifdef VORAMNIA_8265_SURVEY_LAB
static enum iwl_runtime_result scan(struct iwl8265_runtime_session*rt,
 const struct iwl8265_init_session*init,const struct iwl8265_init_ops*o,
 const struct iwl8265_fw_profile*f,struct iwl8265_cmd_hw*hw,unsigned*budget){
 const struct iwl8265_boot_ops*b=o->boot;
 struct iwl8265_survey_transport*t=&rt->transport;
 if(!iwl8265_survey_begin(t,f,&init->scan_board,&init->calibration,o->epoch,o->scan_policy)||
    !iwl8265_command_survey(hw->cmd,t))return IWL_RT_SURVEY_FAILED;
 for(unsigned i=0;i<6;i++){
  const unsigned duration=i==5?IWL_RT_SURVEY_US:IWL_INIT_REPLY_US;
  if(!*budget)return IWL_RT_SURVEY_TIMEOUT;
  if(b->wait.begin(b->ctx,duration)!=1||b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
     !iwl8265_cmd_hw_issue(hw))return IWL_RT_SURVEY_FAILED;
  unsigned advanced=0;
  for(unsigned ticks=0;ticks<duration/IWL_FW_ALIVE_STEP&&*budget;ticks++){
   --*budget;
   if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1)return IWL_RT_SURVEY_FAILED;
   enum iwl_wait_state status=b->wait.poll(b->ctx,1);
   if(status!=IWL_WAIT_READY)return status==IWL_WAIT_TIMEOUT?IWL_RT_SURVEY_TIMEOUT:IWL_RT_SURVEY_FAILED;
   if(iwl8265_cmd_hw_poll(hw)==IWL_NVM_ERROR)return IWL_RT_SURVEY_FAILED;
   status=b->wait.poll(b->ctx,1);
   if(status!=IWL_WAIT_READY)return status==IWL_WAIT_TIMEOUT?IWL_RT_SURVEY_TIMEOUT:IWL_RT_SURVEY_FAILED;
   if(hw->cmd->state==IWL_CMD_DONE)
    return i==5&&t->step==IWL_SURVEY_READY?IWL_RT_SURVEY_READY:IWL_RT_SURVEY_FAILED;
   if(i<5&&hw->cmd->state==IWL_CMD_IDLE){advanced=1;break;}
   if(!iwl8265_cmd_hw_refill_cal(hw))return IWL_RT_SURVEY_FAILED;
  }
  if(!advanced)return IWL_RT_SURVEY_TIMEOUT;
 }
 return IWL_RT_SURVEY_FAILED;
}
#endif
enum iwl_runtime_result iwl8265_runtime_run(struct iwl8265_runtime_session*rt,
 struct iwl8265_init_session*init,const struct iwl8265_runtime_memory*m,
 const struct iwl8265_init_ops*o,const void*fw,size_t n){
 if(!rt||rt->consumed||!init||!init->runtime_ready||!init->consumed||
    !fw||!m||!m->prepare||!m->expose||!m->release||!o||!o->boot||!o->bar||
    !o->cal_adapter||o->cal_adapter!=init->calibration.adapter||
    o->epoch<=init->calibration.epoch||init->calibration.phase!=IWL_CAL_SEALED||
    init->calibration.pending||!o->sram_start||o->sram_start>=o->sram_end||
    o->sram_end-o->sram_start<IWL_CMD_SCD_END||
    !apart((uintptr_t)rt,sizeof(*rt),(uintptr_t)init,sizeof(*init))||
    !apart((uintptr_t)rt,sizeof(*rt),(uintptr_t)fw,n)||
    !apart((uintptr_t)init,sizeof(*init),(uintptr_t)fw,n))return IWL_RT_REJECTED;
 const struct iwl8265_boot_ops*b=o->boot;
 const struct iwl8265_cmd_bar*bar=o->bar;
 if(!b->preflight||!b->start_rx||!b->transfer||!b->section||!b->cpu_done||
    !b->sync_rx||!b->stop||!b->wait.begin||!b->wait.poll||!bar->guard||
    !bar->hold||!bar->release||!bar->read32||!bar->write32||
    !bar->sync||!bar->delay||!bar->contain)return IWL_RT_REJECTED;
 struct iwl8265_upload upload;
 struct iwl8265_fw_profile profile;
 if(!iwl8265_upload_begin(&upload,fw,n,IWL8265_RUNTIME,IWL8265_CHUNK_MAX)||
    !iwl8265_read_profile(fw,n,&profile)||!profile.dqa||profile.command_queue||
    profile.paging_abi!=1||b->preflight(b->ctx)!=1)return IWL_RT_REJECTED;
 rt->consumed=1;init->runtime_ready=0;
 struct iwl8265_runtime_windows w={0};
 struct iwl8265_init_rx rx;
 struct iwl8265_command command;
 struct iwl8265_cmd_bus bus;
 struct iwl8265_cmd_hw hw={0};
 struct scheduler_read read={.ops=o};
 uint32_t index=0;
 enum iwl_runtime_result result=IWL_RT_NO_DMA;
 if(m->prepare(m->ctx,&w)!=1||!windows_ok(&w,init,rt,fw,n)||
    !iwl8265_paging_prepare(&rt->pager,fw,n,&profile,w.paging,o->cal_adapter,o->epoch)||
    !iwl8265_init_rx_prepare(&rx,w.cmd.rx.host,w.cmd.rx.bytes,w.cmd.rx.bus)||
    !iwl8265_init_rx_stage(&rx)||!iwl8265_init_rx_publish(&rx,&index)||
    m->expose(m->ctx)!=1){
  if(m->release(m->ctx,1)!=1)result=IWL_RT_QUARANTINE;
  goto retire;
 }
 const struct iwl8265_rx_layout layout={rx.descriptor_reg,rx.status_reg,index,0};
 const struct iwl8265_init_command_buffers cb={.tx=w.cmd.tx.host,.tx_bytes=w.cmd.tx.bytes,.tx_bus=w.cmd.tx.bus};
 result=IWL_RT_START;
 if(b->start_rx(b->ctx,&layout)!=1)goto stop;
 result=IWL_RT_UPLOAD;
 if(!iwl8265_stream_firmware(&upload,b,&w.cmd.stage,fw,n))goto stop;
 result=IWL_RT_ALIVE;
 if(b->wait.begin(b->ctx,IWL_FW_ALIVE_US)!=1)goto stop;
 for(unsigned i=0;i<IWL_FW_ALIVE_US/IWL_FW_ALIVE_STEP;i++){
  if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1||b->wait.poll(b->ctx,1)!=IWL_WAIT_READY)goto stop;
  const int ready=iwl8265_init_rx_open_runtime(&rx,&command,&profile,o->sram_start,o->sram_end,&cb,scheduler,&read);
  if(ready<0)goto stop;
  if(ready)break;
 }
 if(!rx.command)goto stop;
 result=IWL_RT_SETUP;
 if(b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
    !iwl8265_command_runtime(&command,&rt->pager,&init->calibration,o->cal_adapter,o->epoch,IWL_CAL_RUNTIME_OK)||
    !iwl8265_cmd_bus_bind(&bus,bar,o->epoch,read.seen,o->sram_start,o->sram_end)||
    !iwl8265_cmd_hw_open(&hw,&bus.io,&rx,o->epoch,w.cmd.byte_count.host,w.cmd.byte_count.bytes,w.cmd.byte_count.bus))goto stop;
 unsigned budget=IWL_INIT_COMMAND_POLLS;
 result=IWL_RT_COMMAND;
 for(unsigned i=0;i<IWL_CMD_LIMIT;i++){
  if(!budget){result=IWL_RT_DEADLINE;goto stop;}
  if(b->wait.begin(b->ctx,IWL_INIT_REPLY_US)!=1||b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
     !iwl8265_cmd_hw_issue(&hw))goto stop;
  enum iwl_nvm_result r=IWL_NVM_IGNORE;
  for(unsigned j=0;budget&&j<IWL_INIT_REPLY_US/IWL_FW_ALIVE_STEP;j++){
   --budget;
   if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1)goto stop;
   const enum iwl_wait_state wait=b->wait.poll(b->ctx,1);
   if(wait==IWL_WAIT_TIMEOUT){result=IWL_RT_DEADLINE;goto stop;}
   if(wait!=IWL_WAIT_READY)goto stop;
   r=iwl8265_cmd_hw_poll(&hw);
   if(r==IWL_NVM_ERROR)goto stop;
   if(r!=IWL_NVM_IGNORE){
    const enum iwl_wait_state done=b->wait.poll(b->ctx,1);
    if(done!=IWL_WAIT_READY){if(done==IWL_WAIT_TIMEOUT)result=IWL_RT_DEADLINE;goto stop;}
    break;
   }
  }
  if(r==IWL_NVM_IGNORE){result=IWL_RT_DEADLINE;goto stop;}
  if(r==IWL_NVM_COMPLETE){
   if(init->calibration.phase==IWL_CAL_READY&&iwl8265_paging_ready(&rt->pager,o->cal_adapter,o->epoch))
    result=IWL_RT_REPLAYED;
#ifdef VORAMNIA_8265_SURVEY_LAB
   if(result==IWL_RT_REPLAYED&&o->scan_policy)result=scan(rt,init,o,&profile,&hw,&budget);
#endif
   goto stop;
  }
 }
stop:
 if(read.uncertain){
  (void)bar->contain(bar->ctx,o->epoch);
  result=IWL_RT_QUARANTINE;
  goto retire;
 }
 if(hw.phase==IWL_CMD_HW_ACTIVE&&!iwl8265_cmd_hw_close(&hw))result=IWL_RT_COMMAND;
 if(hw.contained||b->stop(b->ctx)!=1||m->release(m->ctx,1)!=1)result=IWL_RT_QUARANTINE;
retire:
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(result==IWL_RT_SURVEY_READY&&!iwl8265_survey_present(&rt->transport,&rt->view))result=IWL_RT_SURVEY_FAILED;
 iwl8265_survey_wipe(&rt->transport);
#endif
 /* The runtime ACKs do not authorize use after the queue stops. */
 iwl8265_paging_abort(&rt->pager);
 iwl8265_cal_discard(&init->calibration);
 return result;
}
