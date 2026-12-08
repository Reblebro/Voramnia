#include "iwl8265_native_dma.h"
enum { DMA_BYTES=IWL_RX_BYTES+IWL8265_CHUNK_MAX, DMA_PAGES=DMA_BYTES/PAGE_SIZE };
#define DMA_LO 0x100000ULL
#define DMA_END (1ULL<<32)
_Static_assert(DMA_PAGES*PAGE_SIZE==DMA_BYTES,"native DMA geometry");

/* Reserve exactly one contiguous extent, so cleanup can be all-or-nothing.
 * Callers use the kernel's validated, unshared physical allocator state. */
static int claim(struct physmem*m,size_t i,uint64_t at){
 if(m->owned_count>=MAX_ALLOCATIONS||m->free_pages<DMA_PAGES||i>=m->count)return 0;
 const uint64_t lo=m->free[i].base,hi=lo+m->free[i].pages*PAGE_SIZE,end=at+DMA_BYTES;
 if(at<lo||end>hi)return 0;
 if(at>lo&&end<hi){
  if(m->count>=MAX_RANGES)return 0;
  for(size_t j=m->count;j>i+1;j--)m->free[j]=m->free[j-1];
  m->free[i+1]=(struct mem_range){end,(hi-end)/PAGE_SIZE};m->count++;
  m->free[i].pages=(at-lo)/PAGE_SIZE;
 }else if(at>lo)m->free[i].pages=(at-lo)/PAGE_SIZE;
 else if(end<hi)m->free[i]=(struct mem_range){end,(hi-end)/PAGE_SIZE};
 else{
  for(size_t j=i+1;j<m->count;j++)m->free[j-1]=m->free[j];
  m->count--;
 }
 m->owned[m->owned_count++]=(struct mem_range){at,DMA_PAGES};
 m->free_pages-=DMA_PAGES;return 1;
}

static int prepare(void*ctx,struct iwl_boot_buffers*out){
 struct iwl8265_native_dma*m=ctx;
 if(m->mem->count>MAX_RANGES||dmar_guard_identity(m->dmar,m->regs,m->ctx)!=DMAR_IDENTITY)return 0;
 m->consumed=1;
 for(size_t i=0;i<m->mem->count;i++){
  const struct mem_range r=m->mem->free[i];
  if(!r.pages||r.base>=DMA_END||(r.base&(PAGE_SIZE-1))||r.pages>(UINT64_MAX-r.base)/PAGE_SIZE)
   continue;
  uint64_t at=r.base<DMA_LO?DMA_LO:r.base,end=r.base+r.pages*PAGE_SIZE;
  if(end>DMA_END)end=DMA_END;
  for(unsigned tries=0;tries<=DMAR_MAX_RESERVED&&at<end&&DMA_BYTES<=end-at;tries++){
   uint64_t next=0;
   int excludes=dmar_guard_exclusion(m->dmar,at,DMA_BYTES,&next);
   if(excludes<0)return 0;
   if(excludes){at=next;continue;}
   if(!claim(m->mem,i,at))break;
   m->base=at;
   m->cpu=m->view(m->ctx,at,DMA_BYTES);
   if(!m->cpu||((uintptr_t)m->cpu&(PAGE_SIZE-1))||
      (uintptr_t)m->cpu>UINTPTR_MAX-DMA_BYTES)return 0;
   uint8_t*p=m->cpu;
   for(size_t j=0;j<DMA_BYTES;j++)p[j]=0;
   out->rx=(struct iwl_boot_window){p,at,IWL_RX_BYTES};
   out->stage=(struct iwl_boot_window){p+IWL_RX_BYTES,at+IWL_RX_BYTES,IWL8265_CHUNK_MAX};
   return 1;
  }
 }
 return 0;
}
static int expose(void*ctx){
 struct iwl8265_native_dma*m=ctx;
 if(!m->base||m->live||dmar_guard_identity(m->dmar,m->regs,m->ctx)!=DMAR_IDENTITY)return 0;
 m->live=1;return 1;
}
static int release(void*ctx,int idle){
 struct iwl8265_native_dma*m=ctx;
 if(!m->base)return 1;
 if((m->live&&!idle)||!phys_free(m->mem,m->base,DMA_PAGES))return 0;
 m->base=0;m->cpu=0;m->live=0;return 1;
}
enum iwl8265_boot_result iwl8265_native_boot_once(
 struct iwl8265_native_dma*m,const struct iwl8265_boot_ops*ops,const void*fw,size_t size){
 if(!m||!m->mem||!m->dmar||!m->regs||!m->view||m->base||m->live||m->consumed)
  return IWL_BOOT_REJECTED;
 const struct iwl_boot_memory memory={m,prepare,expose,release};
 return iwl8265_boot_run(&memory,ops,fw,size);
}
