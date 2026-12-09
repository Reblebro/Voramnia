#include "iwl8265_boot_core.h"
static int disjoint(uint64_t a,uint64_t b,uint64_t alen,uint64_t blen){
 return a<=UINT64_MAX-alen&&b<=UINT64_MAX-blen&&(a+alen<=b||b+blen<=a);
}
static int valid_pair(const struct iwl_boot_buffers*b){
 const struct iwl_boot_window*r=&b->rx,*s=&b->stage;
 return r->host&&s->host&&r->bus&&s->bus&&r->bytes==IWL_RX_BYTES&&s->bytes==IWL8265_CHUNK_MAX&&
        r->bus<=(1ull<<36)-IWL_RX_BYTES&&s->bus<=(1ull<<36)-IWL8265_CHUNK_MAX&&
        !((((uintptr_t)r->host|(uintptr_t)s->host)|r->bus|s->bus)&(IWL_RX_PAGE-1))&&
        disjoint((uintptr_t)r->host,(uintptr_t)s->host,r->bytes,s->bytes)&&
        disjoint(r->bus,s->bus,r->bytes,s->bytes);
}
enum iwl8265_boot_result iwl8265_boot_run(const struct iwl_boot_memory*memory,
                                         const struct iwl8265_boot_ops*ops,const void*fw,size_t size){
 if(!memory||!memory->prepare||!memory->expose||!memory->release||!ops||!ops->preflight||
    !ops->start_rx||!ops->transfer||!ops->section||!ops->cpu_done||!ops->sync_rx||!ops->stop||!ops->wait.begin||!ops->wait.poll)
  return IWL_BOOT_REJECTED;
 struct iwl8265_upload upload;
 if(!iwl8265_upload_begin(&upload,fw,size,IWL8265_INIT,IWL8265_CHUNK_MAX))return IWL_BOOT_REJECTED;
 if(ops->preflight(ops->ctx)!=1)return IWL_BOOT_NOT_OWNED;
 struct iwl_boot_buffers buffers={0};
 struct iwl8265_rx_layout rx;
 if(memory->prepare(memory->ctx,&buffers)!=1||!valid_pair(&buffers)||
    !iwl8265_rx_prepare(buffers.rx.host,buffers.rx.bytes,buffers.rx.bus,&rx)||
    !iwl8265_rx_verify(buffers.rx.host,buffers.rx.bytes,buffers.rx.bus,&rx))
  return memory->release(memory->ctx,0)?IWL_BOOT_NO_DMA:IWL_BOOT_QUARANTINED;
 if(memory->expose(memory->ctx)!=1){
  /* No transport callback has received the buffers yet. */
  return memory->release(memory->ctx,1)?IWL_BOOT_NO_DMA:IWL_BOOT_QUARANTINED;
 }
 enum iwl8265_boot_result result=IWL_BOOT_START_FAILED;
 if(ops->start_rx(ops->ctx,&rx)!=1)goto stop;
 result=IWL_BOOT_TRANSFER_FAILED;
 unsigned cpu=1,sections=0;
 struct iwl8265_chunk chunk;
 int next;
 while((next=iwl8265_upload_next(&upload,&chunk))==1){
  if(chunk.cpu!=cpu){
   if(cpu!=1||chunk.cpu!=2||ops->cpu_done(ops->ctx,1)!=1)goto stop;
   cpu=2;sections=0;
  }
  if(chunk.source>size||chunk.length>size-chunk.source)goto stop;
  const unsigned char*source=(const unsigned char*)fw+chunk.source;
  unsigned char*dst=buffers.stage.host;
  for(unsigned i=0;i<chunk.length;i++)dst[i]=source[i];
  struct iwl8265_fh_write writes[IWL8265_FH_WRITES];uint32_t complete=0;
  if(!iwl8265_upload_fh(&chunk,buffers.stage.bus,writes)||
     ops->transfer(ops->ctx,&chunk,writes,&complete)!=1||
     !iwl8265_upload_complete(&upload,complete,1))goto stop;
  if(chunk.section_done&&ops->section(ops->ctx,cpu,++sections)!=1)goto stop;
 }
 if(next||cpu!=2||ops->cpu_done(ops->ctx,2)!=1)goto stop;
 result=IWL_BOOT_BAD_RX;
 if(!ops->wait.begin(ops->ctx,IWL_FW_ALIVE_US))goto stop;
 result=IWL_BOOT_ALIVE_TIMEOUT;
 for(unsigned i=0;i<IWL_FW_ALIVE_US/IWL_FW_ALIVE_STEP;i++){
  if(ops->sync_rx(ops->ctx,IWL_FW_ALIVE_STEP)!=1){result=IWL_BOOT_BAD_RX;break;}
  const enum iwl_wait_state pending=ops->wait.poll(ops->ctx,1);
  if(pending!=IWL_WAIT_READY){
   if(pending!=IWL_WAIT_TIMEOUT)result=IWL_BOOT_BAD_RX;
   break;
  }
  enum iwl8265_alive_state alive;
  int r=iwl8265_rx_completed(&rx,buffers.rx.host,buffers.rx.bytes,&alive);
  if(r<0){result=IWL_BOOT_BAD_RX;break;}
  if(r>0){
   result=alive==IWL8265_ALIVE_OK?IWL_BOOT_ALIVE:
          alive==IWL8265_ALIVE_RADIO_BLOCKED?IWL_BOOT_RX_RADIO_BLOCKED:IWL_BOOT_FIRMWARE_ERROR;
   break;
  }
 }
stop:
 if(ops->stop(ops->ctx)!=1)return IWL_BOOT_QUARANTINED;
 return memory->release(memory->ctx,1)?result:IWL_BOOT_QUARANTINED;
}
