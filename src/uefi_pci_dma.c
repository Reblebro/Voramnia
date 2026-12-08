#include "uefi_pci_dma.h"
enum { ALLOCATE_ANY=0, BOOT_SERVICES_DATA=4, DMA_COMMON_32=2 };
int efi_dma_release(struct efi_dma_window*w,int proven_quiescent){
 if(!w)return 0;
 if(w->hardware_live&&!proven_quiescent)return 0;
 w->ready=0;
 w->hardware_live=0;
 if(w->mapped){
  if(w->pci->unmap(w->pci,w->cookie)!=0)return 0;
  w->mapped=0;
  w->cookie=0;
 }
 if(w->host){
  if(w->pci->free_buffer(w->pci,w->pages,w->host)!=0)return 0;
  w->host=0;
 }
 w->pci=0;w->pages=0;w->bus=0;return 1;
}
int efi_dma_prepare(struct efi_dma_window*w,struct pci_io*p,size_t pages){
 if(!w||w->pci||w->host||w->mapped||w->hardware_live||w->ready||
    !p||!p->alloc_buffer||!p->free_buffer||!p->map||!p->unmap||
    !pages||pages>EFI_DMA_MAX_PAGES)return 0;
 void*host=0;
 if(p->alloc_buffer(p,ALLOCATE_ANY,BOOT_SERVICES_DATA,pages,&host,0)!=0||!host)return 0;
 w->pci=p;w->host=host;w->pages=pages;
 int success=0;
 if(!((uintptr_t)host&(EFI_DMA_PAGE-1))){
  size_t len=pages*EFI_DMA_PAGE,requested=len;
  uint64_t bus=0;void*cookie=0;
  if(p->map(p,DMA_COMMON_32,host,&len,&bus,&cookie)==0){
   /* Some identity mappings report a null cookie; status, not cookie
    * truthiness, is what records whether Unmap is owed. */
   w->mapped=1;w->cookie=cookie;
   if(len==requested&&bus&&!(bus&(EFI_DMA_PAGE-1))&&bus<=(1ull<<32)-requested){
    w->bus=bus;
    uint8_t*d=host;
    for(size_t i=0;i<requested;i++)d[i]=0;
    w->ready=1;success=1;
   }
  }
 }
 if(!success)efi_dma_release(w,0);
 return success;
}
int efi_dma_mark_live(struct efi_dma_window*w){
 if(!w||!w->ready||!w->mapped||w->hardware_live)return 0;
 w->hardware_live=1;return 1;
}
