#include "iwl8265_native_platform.h"

static uint64_t le(const uint8_t*p,unsigned n){
 uint64_t r=0;for(unsigned i=0;i<n;i++)r|=(uint64_t)p[i]<<(8*i);return r;
}

void* iwl8265_platform_wb(void*ctx,uint64_t at,size_t size){
 const struct iwl8265_native_platform*p=ctx;
 if(!p||!p->boot||!p->vm||at<0x100000||at>=(1ULL<<32)||size>(1ULL<<32)-at||
    !size||((at|size)&4095))return 0;
 const struct boot_info*b=p->boot;
 if(!b->memory_map||b->descriptor_size<40||!b->map_size||b->map_size%b->descriptor_size||
    b->map_size/b->descriptor_size>8192)return 0;
 const uint8_t*map=b->memory_map;
 unsigned covers=0;
 for(size_t i=0;i<b->map_size;i+=b->descriptor_size){
  const uint8_t*d=map+i;
  const uint64_t lo=le(d+8,8),n=le(d+24,8),attributes=le(d+32,8);
  if(!n)continue;
  if((lo&4095)||n>(UINT64_MAX-lo)/4096)return 0;
  const uint64_t hi=lo+n*4096;
  if(at>=hi||lo>=at+size)continue;
  /* Refuse overlapping descriptors, unproven RAM, and firmware runtime use.
   * A single exact conventional WB extent must cover the entire reservation. */
  if(++covers!=1||at<lo||at+size>hi||le(d,4)!=7||
     !(attributes&8)||(attributes&((1ULL<<63)|0x23000)))return 0;
 }
 return covers&&vm_wb_identity(p->vm,at,size)?(void*)(uintptr_t)at:0;
}

static int live_regs(void*ctx,uint64_t a,unsigned off,uint32_t*out){
 const struct iwl8265_native_platform*p=ctx;
 return p&&dmar_native_read((void*)&p->probe,a,off,out);
}

int iwl8265_platform_prepare(struct iwl8265_native_platform*p,struct iwl8265_native_dma*dma,
                            const struct boot_info*b,struct vm*v,struct physmem*m,
                            const struct pci_inventory*inv,pci_read pci,void*ctx,int own_paging){
 if(!p||!dma||!b||!v||!m||!own_paging||!m->free_pages||
    dma->consumed||dma->live||dma->base||p->boot||
    iwl_native_validate(&b->wlan,inv,pci,ctx)!=IWL_NATIVE_WINDOW_READY)return 0;
 p->policy=dmar_native_prepare(b,v,own_paging,&p->probe);
 if(p->policy!=DMAR_IDENTITY||
    !iwl_native_map_flow_pages(&b->wlan,v,b->memory_map,b->map_size,b->descriptor_size))
  return 0;
 p->boot=b;p->vm=v;
 *dma=(struct iwl8265_native_dma){
  .mem=m,.dmar=p->probe.guard,.regs=live_regs,.view=iwl8265_platform_wb,.ctx=p
 };
 return 1;
}
