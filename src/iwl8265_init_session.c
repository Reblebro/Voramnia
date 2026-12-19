#include "iwl8265_init_session.h"
#include "iwl8265_boot_stream.h"

static int apart(uint64_t a,size_t n,uint64_t b,size_t m){
 return n<=UINT64_MAX-a&&m<=UINT64_MAX-b&&(a+n<=b||b+m<=a);
}
static int windows_ok(const struct iwl8265_init_windows*w, const struct iwl8265_init_session*s,
 const void*fw,size_t fw_size,const struct iwl8265_scan_board*out){
 const struct iwl_boot_window *windows[]={&w->rx,&w->stage,&w->tx,&w->byte_count};
 const size_t sizes[]={IWL_INIT_RX_BYTES,IWL8265_CHUNK_MAX,IWL_CMD_ARENA_BYTES,IWL_CMD_BC_BYTES};
 for(unsigned i=0;i<4;i++){
  const struct iwl_boot_window*x=windows[i];
  const uintptr_t h=(uintptr_t)x->host;
  if(!h||!x->bus||x->bytes!=sizes[i]||((h|x->bus)&(IWL_RX_PAGE-1u))||
     x->bus>(1ull<<36)-x->bytes||
     !apart(h,x->bytes,(uintptr_t)s,sizeof(*s))||
     !apart(h,x->bytes,(uintptr_t)fw,fw_size)||
     !apart(h,x->bytes,(uintptr_t)out,sizeof(*out)))return 0;
  for(unsigned j=0;j<i;j++)
   if(!apart(h,x->bytes,(uintptr_t)windows[j]->host,windows[j]->bytes)||
      !apart(x->bus,x->bytes,windows[j]->bus,windows[j]->bytes))return 0;
 }
 return 1;
}
static void scrub(struct iwl8265_init_session*s){
 volatile uint8_t*bytes=s->nvm;
 for(size_t i=0;i<sizeof(s->nvm);i++)bytes[i]=0;
}
struct scheduler_source {
 const struct iwl8265_init_ops *ops;
 unsigned uncertain;
 uint32_t observed;
};
static int observe_scd(void*ctx,uint32_t*out){
 struct scheduler_source *s=ctx;
 const struct iwl8265_cmd_bar *b=s->ops->bar;
 const uint64_t epoch=s->ops->epoch;
 const int answer=iwl8265_cmd_bar_read_scheduler(b,epoch,&s->observed);
 if(answer<0){s->uncertain=1;return 0;}
 if(answer!=1||(s->ops->sram_allowed&&!s->ops->sram_allowed(s->observed)))return 0;
 *out=s->observed;return 1;
}
#ifdef VORAMNIA_8265_CAL_LAB
static enum iwl_init_session_result calibrate(struct iwl8265_init_session*s,
 const struct iwl8265_init_ops*o,const struct iwl8265_fw_profile*f,
 const struct iwl8265_scan_board*board,struct iwl8265_cmd_hw*hw,unsigned *budget){
 const struct iwl8265_boot_ops*b=o->boot;
 if(!iwl8265_cal_init(&s->calibration,f,board,o->cal_adapter,o->epoch,IWL_CAL_INIT_OK)||
    !iwl8265_command_calibrate(hw->cmd,&s->calibration))return IWL_INIT_CAL_FAILED;
 for(unsigned step=0;step<2;step++){
  const unsigned duration=step?IWL_INIT_CAL_US:IWL_INIT_REPLY_US;
  if(!*budget)return IWL_INIT_CAL_TIMEOUT;
  if(b->wait.begin(b->ctx,duration)!=1||b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
     !iwl8265_cmd_hw_issue(hw))return IWL_INIT_CAL_FAILED;
  for(unsigned t=0;t<duration/IWL_FW_ALIVE_STEP&&*budget;t++){
   --*budget;
   if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1)return IWL_INIT_CAL_FAILED;
   const enum iwl_wait_state before=b->wait.poll(b->ctx,1);
   if(before!=IWL_WAIT_READY)return before==IWL_WAIT_TIMEOUT?IWL_INIT_CAL_TIMEOUT:IWL_INIT_CAL_FAILED;
   if(iwl8265_cmd_hw_poll(hw)==IWL_NVM_ERROR)return IWL_INIT_CAL_FAILED;
   const enum iwl_wait_state after=b->wait.poll(b->ctx,1);
   if(after!=IWL_WAIT_READY)return after==IWL_WAIT_TIMEOUT?IWL_INIT_CAL_TIMEOUT:IWL_INIT_CAL_FAILED;
   if(step&&hw->cmd->state==IWL_CMD_DONE&&s->calibration.phase==IWL_CAL_SEALED)
    return IWL_INIT_CALIBRATED;
   if(!step&&hw->cmd->state==IWL_CMD_IDLE&&s->calibration.phase==IWL_CAL_INIT_PHY)break;
   if(!iwl8265_cmd_hw_refill_cal(hw))return IWL_INIT_CAL_FAILED;
  }
  if(step||s->calibration.phase!=IWL_CAL_INIT_PHY)return IWL_INIT_CAL_TIMEOUT;
 }
 return IWL_INIT_CAL_FAILED;
}
#endif
enum iwl_init_session_result iwl8265_init_alive_result(enum iwl8265_alive_state alive){
 return alive==IWL8265_ALIVE_RADIO_BLOCKED?IWL_INIT_RADIO_BLOCKED:IWL_INIT_INVALID_ALIVE;
}
enum iwl_init_session_result iwl8265_init_session_run(struct iwl8265_init_session*s,
 const struct iwl8265_init_memory*m,const struct iwl8265_init_ops*o,
 const void*fw,size_t n,struct iwl8265_scan_board*out){
 if(!s||!out||!fw||!m||!o||
    !apart((uintptr_t)out,sizeof(*out),(uintptr_t)s,sizeof(*s))||
    !apart((uintptr_t)out,sizeof(*out),(uintptr_t)fw,n)||
    !apart((uintptr_t)s,sizeof(*s),(uintptr_t)fw,n))return IWL_INIT_REJECTED;
 *out=(struct iwl8265_scan_board){0};
 if(s->consumed||!m->prepare||!m->expose||!m->release||!o->boot||!o->bar||
    !o->epoch||!o->sram_start||o->sram_start>=o->sram_end||
    o->sram_end-o->sram_start<IWL_CMD_SCD_END)return IWL_INIT_REJECTED;
 const struct iwl8265_boot_ops *b=o->boot;
 const struct iwl8265_cmd_bar *bar=o->bar;
 if(!b->preflight||!b->start_rx||!b->transfer||!b->section||!b->cpu_done||
    !b->sync_rx||!b->stop||!b->wait.begin||!b->wait.poll||!bar->guard||
    !bar->hold||!bar->release||!bar->read32||!bar->write32||
    !bar->sync||!bar->delay||!bar->contain)return IWL_INIT_REJECTED;
 struct iwl8265_upload upload;
 struct iwl8265_fw_profile profile;
 if(!iwl8265_upload_begin(&upload,fw,n,IWL8265_INIT,IWL8265_CHUNK_MAX)||
    !iwl8265_read_profile(fw,n,&profile)||!profile.dqa||profile.command_queue||
    profile.nvm_version!=3||b->preflight(b->ctx)!=1)return IWL_INIT_REJECTED;

 struct iwl8265_init_windows w={0};
 struct iwl8265_init_rx rx;
 struct iwl8265_command command;
 struct iwl8265_cmd_bus bus;
 struct iwl8265_cmd_hw hw={0};
 struct scheduler_source source={.ops=o};
 struct iwl8265_scan_board board={0};
 uint32_t index=0;
 s->consumed=1;
 scrub(s);
#ifdef VORAMNIA_8265_CAL_LAB
 iwl8265_cal_discard(&s->calibration);
#endif
 if(m->prepare(m->ctx,&w)!=1||!windows_ok(&w,s,fw,n,out)||
    !iwl8265_init_rx_prepare(&rx,w.rx.host,w.rx.bytes,w.rx.bus)||
    !iwl8265_init_rx_stage(&rx)||!iwl8265_init_rx_publish(&rx,&index)||
    m->expose(m->ctx)!=1)
  return m->release(m->ctx,1)==1?IWL_INIT_DMA_UNAVAILABLE:IWL_INIT_QUARANTINED;
 const struct iwl8265_rx_layout layout={rx.descriptor_reg,rx.status_reg,index,0};
 const struct iwl8265_init_command_buffers cb={w.tx.host,s->nvm,w.tx.bytes,sizeof(s->nvm),w.tx.bus};
 enum iwl_init_session_result result=IWL_INIT_START_FAILED;
 if(b->start_rx(b->ctx,&layout)!=1)goto stop;
 result=IWL_INIT_UPLOAD_FAILED;
 if(!iwl8265_stream_firmware(&upload,b,&w.stage,fw,n))goto stop;

 result=IWL_INIT_NO_ALIVE;
 if(b->wait.begin(b->ctx,IWL_FW_ALIVE_US)!=1){result=IWL_INIT_INVALID_ALIVE;goto stop;}
 for(unsigned sample=0;sample<IWL_FW_ALIVE_US/IWL_FW_ALIVE_STEP;sample++){
  if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1){result=IWL_INIT_INVALID_ALIVE;goto stop;}
  const enum iwl_wait_state wait=b->wait.poll(b->ctx,1);
  if(wait!=IWL_WAIT_READY){
   if(wait!=IWL_WAIT_TIMEOUT)result=IWL_INIT_INVALID_ALIVE;
   goto stop;
  }
  const int ready=iwl8265_init_rx_open_live_commands(&rx,&command,&profile,o->sram_start,
                       o->sram_end,&cb,observe_scd,&source);
  if(ready<0){result=iwl8265_init_alive_result(rx.alive);goto stop;}
  if(ready>0)break;
 }
 if(!rx.command)goto stop;
 result=IWL_INIT_COMMAND_FAILED;
 if(b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
    !iwl8265_cmd_bus_bind(&bus,bar,o->epoch,source.observed,o->sram_start,o->sram_end)||
    !iwl8265_cmd_hw_open(&hw,&bus.io,&rx,o->epoch,w.byte_count.host,w.byte_count.bytes,w.byte_count.bus))goto stop;
 unsigned budget=IWL_INIT_COMMAND_POLLS;
 for(unsigned issued=0;issued<IWL_CMD_LIMIT;issued++){
  if(!budget){result=IWL_INIT_REPLY_TIMEOUT;goto stop;}
  if(b->wait.begin(b->ctx,IWL_INIT_REPLY_US)!=1||b->wait.poll(b->ctx,1)!=IWL_WAIT_READY||
     !iwl8265_cmd_hw_issue(&hw))goto stop;
  enum iwl_nvm_result reply=IWL_NVM_IGNORE;
  for(unsigned ticks=0;ticks<IWL_INIT_REPLY_US/IWL_FW_ALIVE_STEP&&budget;ticks++,budget--){
   if(b->sync_rx(b->ctx,IWL_FW_ALIVE_STEP)!=1)goto stop;
   const enum iwl_wait_state wait=b->wait.poll(b->ctx,1);
   if(wait==IWL_WAIT_TIMEOUT){result=IWL_INIT_REPLY_TIMEOUT;goto stop;}
   if(wait!=IWL_WAIT_READY)goto stop;
   reply=iwl8265_cmd_hw_poll(&hw);
   if(reply==IWL_NVM_ERROR)goto stop;
   if(reply!=IWL_NVM_IGNORE){
    budget--;
    const enum iwl_wait_state observed=b->wait.poll(b->ctx,1);
    if(observed==IWL_WAIT_TIMEOUT){result=IWL_INIT_REPLY_TIMEOUT;goto stop;}
    if(observed!=IWL_WAIT_READY)goto stop;
    break;
   }
  }
  if(reply==IWL_NVM_IGNORE){result=IWL_INIT_REPLY_TIMEOUT;goto stop;}
  if(reply==IWL_NVM_COMPLETE){
   result=iwl8265_scan_board_read(&command.nvm,&board)?IWL_INIT_BOARD_READY:IWL_INIT_INVALID_BOARD;
#ifdef VORAMNIA_8265_CAL_LAB
   if(result==IWL_INIT_BOARD_READY&&o->cal_adapter)
    result=calibrate(s,o,&profile,&board,&hw,&budget);
#endif
   break;
  }
 }
stop:
 if(source.uncertain){
  (void)bar->contain(bar->ctx,o->epoch);
  scrub(s);
#ifdef VORAMNIA_8265_CAL_LAB
  iwl8265_cal_discard(&s->calibration);
#endif
  return IWL_INIT_QUARANTINED;
 }
 if(hw.phase==IWL_CMD_HW_ACTIVE&&!iwl8265_cmd_hw_close(&hw))result=IWL_INIT_COMMAND_FAILED;
 scrub(s);
 /* No further BAR operations after a possibly delivered or untrusted
  * register write. The owner must retain all pages until reset. */
 if(hw.contained||b->stop(b->ctx)!=1||m->release(m->ctx,1)!=1)result=IWL_INIT_QUARANTINED;
#ifdef VORAMNIA_8265_CAL_LAB
 if(result!=IWL_INIT_CALIBRATED)iwl8265_cal_discard(&s->calibration);
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
 s->runtime_ready=result==IWL_INIT_CALIBRATED;
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(s->runtime_ready)s->scan_board=board;
#endif
#endif
 if(result==IWL_INIT_BOARD_READY||result==IWL_INIT_CALIBRATED)*out=board;
 return result;
}
