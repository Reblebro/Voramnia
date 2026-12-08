#include "iwl8265_boot.h"
struct efi_provider {struct iwl8265_boot_session*s;struct pci_io*pci;};
static int efi_prepare(void*ctx,struct iwl_boot_buffers*b){
 struct efi_provider*m=ctx;
 if(!efi_dma_prepare(&m->s->rx,m->pci,IWL_RX_BYTES/EFI_DMA_PAGE)||
    !efi_dma_prepare(&m->s->stage,m->pci,IWL8265_CHUNK_MAX/EFI_DMA_PAGE))return 0;
 b->rx=(struct iwl_boot_window){m->s->rx.host,m->s->rx.bus,IWL_RX_BYTES};
 b->stage=(struct iwl_boot_window){m->s->stage.host,m->s->stage.bus,IWL8265_CHUNK_MAX};
 return 1;
}
static int efi_expose(void*ctx){
 struct efi_provider*m=ctx;
 return efi_dma_mark_live(&m->s->rx)&&efi_dma_mark_live(&m->s->stage);
}
static int efi_release(void*ctx,int quiescent){
 struct efi_provider*m=ctx;
 int a=efi_dma_release(&m->s->stage,quiescent);
 int b=efi_dma_release(&m->s->rx,quiescent);
 return a&&b;
}
enum iwl8265_boot_result iwl8265_boot_once(struct iwl8265_boot_session*s,struct pci_io*pci,
                                          const struct iwl8265_boot_ops*ops,const void*fw,size_t size){
 if(!s||!pci||s->rx.pci||s->stage.pci||s->rx.hardware_live||s->stage.hardware_live)
  return IWL_BOOT_REJECTED;
 struct efi_provider state={s,pci};
 const struct iwl_boot_memory memory={&state,efi_prepare,efi_expose,efi_release};
 return iwl8265_boot_run(&memory,ops,fw,size);
}
