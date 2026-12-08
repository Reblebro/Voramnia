#include "iwl8265_boot.h"
static int release_both(struct iwl8265_boot_session*s,int quiescent){
 int a=efi_dma_release(&s->stage,quiescent);
 int b=efi_dma_release(&s->rx,quiescent);
 return a&&b;
}
enum iwl8265_boot_result iwl8265_boot_once(struct iwl8265_boot_session*s,struct pci_io*pci,
                                          const struct iwl8265_boot_ops*ops,const void*fw,size_t size){
 if(!s||!pci||!ops||!ops->preflight||!ops->start_rx||!ops->transfer||
    !ops->section||!ops->cpu_done||!ops->sync_rx||!ops->stop||s->rx.pci||s->stage.pci||
    s->rx.hardware_live||s->stage.hardware_live)return IWL_BOOT_REJECTED;
 struct iwl8265_upload upload;
 if(!iwl8265_upload_begin(&upload,fw,size,IWL8265_INIT,IWL8265_CHUNK_MAX))return IWL_BOOT_REJECTED;
 if(ops->preflight(ops->ctx)!=1)return IWL_BOOT_NOT_OWNED;
 struct iwl8265_rx_layout rx;
 if(!efi_dma_prepare(&s->rx,pci,IWL_RX_BYTES/EFI_DMA_PAGE)||
    !efi_dma_prepare(&s->stage,pci,IWL8265_CHUNK_MAX/EFI_DMA_PAGE)||
    !iwl8265_rx_prepare(s->rx.host,s->rx.pages*EFI_DMA_PAGE,s->rx.bus,&rx))
  return release_both(s,0)?IWL_BOOT_NO_DMA:IWL_BOOT_QUARANTINED;
 if(!efi_dma_mark_live(&s->rx)||!efi_dma_mark_live(&s->stage)){
  /* No transport callback has received the buffers yet. */
  return release_both(s,1)?IWL_BOOT_NO_DMA:IWL_BOOT_QUARANTINED;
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
  unsigned char*dst=s->stage.host;
  for(unsigned i=0;i<chunk.length;i++)dst[i]=source[i];
  struct iwl8265_fh_write writes[IWL8265_FH_WRITES];uint32_t complete=0;
  if(!iwl8265_upload_fh(&chunk,s->stage.bus,writes)||
     ops->transfer(ops->ctx,&chunk,writes,&complete)!=1||
     !iwl8265_upload_complete(&upload,complete,1))goto stop;
  if(chunk.section_done&&ops->section(ops->ctx,cpu,++sections)!=1)goto stop;
 }
 if(next||cpu!=2||ops->cpu_done(ops->ctx,2)!=1)goto stop;
 result=IWL_BOOT_ALIVE_TIMEOUT;
 for(unsigned i=0;i<500;i++){
  if(ops->sync_rx(ops->ctx,1000)!=1){result=IWL_BOOT_BAD_RX;break;}
  enum iwl8265_alive_state alive;
  int r=iwl8265_rx_completed(&rx,s->rx.host,s->rx.pages*EFI_DMA_PAGE,&alive);
  if(r<0){result=IWL_BOOT_BAD_RX;break;}
  if(r>0){
   result=alive==IWL8265_ALIVE_OK?IWL_BOOT_ALIVE:
          alive==IWL8265_ALIVE_RADIO_BLOCKED?IWL_BOOT_RX_RADIO_BLOCKED:IWL_BOOT_FIRMWARE_ERROR;
   break;
  }
 }
stop:
 if(ops->stop(ops->ctx)!=1)return IWL_BOOT_QUARANTINED;
 return release_both(s,1)?result:IWL_BOOT_QUARANTINED;
}
