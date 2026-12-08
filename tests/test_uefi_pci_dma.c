#include "uefi_pci_dma.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
_Alignas(4096) static unsigned char bytes[4*4096];
static unsigned allocated,map_count,unmap_count,free_count,bad_alloc,bad_map,short_map,bad_unmap,bad_free;
static unsigned wrong_host,identity_cookie;
static uint64_t next_bus;
static int cookie;
static status alloc(struct pci_io*p,unsigned a,unsigned m,size_t n,void**v,uint64_t attrs){
 (void)p;assert(a==0&&m==4&&attrs==0&&n>0&&n<=4&&!allocated);
 if(bad_alloc)return 1;
 *v=bytes+wrong_host;allocated=1;return 0;
}
static status map(struct pci_io*p,unsigned op,void*host,size_t*n,uint64_t*b,void**mapping){
 (void)p;assert(op==2&&host==bytes&&allocated);
 map_count++;
 assert(*n&&*n%4096==0);
 if(bad_map)return 1;
 if(short_map)*n-=4096;
 *b=next_bus;*mapping=identity_cookie?0:&cookie;
 return 0;
}
static status unmap(struct pci_io*p,void*m){
 (void)p;assert(allocated&&m==(identity_cookie?0:&cookie));unmap_count++;
 return bad_unmap;
}
static status release(struct pci_io*p,size_t n,void*v){
 (void)p;assert(allocated&&n&&n<=4&&v==bytes+wrong_host);free_count++;
 if(bad_free)return 1;
 allocated=0;return 0;
}
static struct pci_io pci={.map=map,.unmap=unmap,.alloc_buffer=alloc,.free_buffer=release};
static void reset(void){
 assert(!allocated);map_count=unmap_count=free_count=bad_alloc=bad_map=short_map=bad_unmap=bad_free=0;
 wrong_host=identity_cookie=0;next_bus=0x80c01000;
 memset(bytes,0xaa,sizeof bytes);
}
int main(void){
 struct efi_dma_window w={0};
 reset();
 assert(!efi_dma_prepare(&w,&pci,0)&&!allocated);
 assert(efi_dma_prepare(&w,&pci,3)&&allocated&&w.ready&&w.mapped&&w.bus==next_bus&&w.pages==3);
 for(size_t i=0;i<sizeof bytes;i++)assert(bytes[i]==(i<3*4096?0:0xaa));
 assert(!efi_dma_prepare(&w,&pci,3));
 assert(efi_dma_mark_live(&w)&&!efi_dma_mark_live(&w));
 assert(!efi_dma_release(&w,0)&&map_count==1&&!unmap_count&&!free_count);
 assert(efi_dma_release(&w,1)&&unmap_count==1&&free_count==1&&!allocated);
 reset();next_bus=0xfffff000;
 assert(!efi_dma_prepare(&w,&pci,2)&&map_count==1&&unmap_count==1&&free_count==1&&!allocated);
 reset();short_map=1;bad_unmap=1;
 assert(!efi_dma_prepare(&w,&pci,3)&&allocated&&!w.ready&&w.mapped&&unmap_count==1&&!free_count);
 assert(!efi_dma_prepare(&w,&pci,3));
 bad_unmap=0;assert(efi_dma_release(&w,0)&&unmap_count==2&&free_count==1&&!allocated);
 reset();bad_map=1;bad_free=1;
 assert(!efi_dma_prepare(&w,&pci,3)&&allocated&&!w.mapped&&!unmap_count&&free_count==1);
 bad_free=0;assert(efi_dma_release(&w,0)&&free_count==2);
 reset();bad_alloc=1;assert(!efi_dma_prepare(&w,&pci,3)&&!map_count&&!free_count);
 reset();wrong_host=1;assert(!efi_dma_prepare(&w,&pci,3)&&!map_count&&free_count==1);
 reset();identity_cookie=1;
 assert(efi_dma_prepare(&w,&pci,1)&&!w.cookie&&w.mapped);
 assert(efi_dma_release(&w,0)&&unmap_count==1&&free_count==1);
 puts("PASS: EFI coherent DMA mapping, distinct device address, size/range checks, and safe unmap before free");
}
