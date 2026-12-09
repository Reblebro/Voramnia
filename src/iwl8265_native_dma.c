#include "iwl8265_native_dma.h"
enum { DMA_BYTES=IWL_NATIVE_DMA_BYTES, DMA_PAGES=DMA_BYTES/PAGE_SIZE };
#define DMA_LO 0x100000ULL
#define DMA_END (1ULL<<32)
_Static_assert(DMA_PAGES*PAGE_SIZE==DMA_BYTES,"native DMA geometry");

/* Reserve exactly one contiguous extent, so cleanup can be all-or-nothing.
 * Callers use the kernel's validated, unshared physical allocator state. */
static int claim(struct physmem*m,size_t i,uint64_t at,size_t bytes){
 const size_t pages=bytes/PAGE_SIZE;
 if(m->owned_count>=MAX_ALLOCATIONS||m->free_pages<pages||i>=m->count)return 0;
 const uint64_t lo=m->free[i].base,hi=lo+m->free[i].pages*PAGE_SIZE,end=at+bytes;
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
 m->owned[m->owned_count++]=(struct mem_range){at,pages};
 m->free_pages-=pages;return 1;
}

static int reserve(struct iwl8265_native_dma*m,size_t bytes,size_t alignment){
 if(m->mem->count>MAX_RANGES||dmar_guard_identity(m->dmar,m->regs,m->ctx)!=DMAR_IDENTITY)return 0;
 m->consumed=1;
 for(size_t i=0;i<m->mem->count;i++){
  const struct mem_range r=m->mem->free[i];
  if(!r.pages||r.base>=DMA_END||(r.base&(PAGE_SIZE-1))||r.pages>(UINT64_MAX-r.base)/PAGE_SIZE)
   continue;
  uint64_t at=r.base<DMA_LO?DMA_LO:r.base,end=r.base+r.pages*PAGE_SIZE;
  if(end>DMA_END)end=DMA_END;
  for(unsigned tries=0;tries<=DMAR_MAX_RESERVED&&at<end&&bytes<=end-at;tries++){
   at=(at+alignment-1)&~(uint64_t)(alignment-1);
   if(at>=end||bytes>end-at)break;
   uint64_t next=0;
   int excludes=dmar_guard_exclusion(m->dmar,at,bytes,&next);
   if(excludes<0)return 0;
   if(excludes){at=next;continue;}
   if(!claim(m->mem,i,at,bytes))break;
   m->base=at;
   m->cpu=m->view(m->ctx,at,bytes);
   if(!m->cpu||((uintptr_t)m->cpu&(PAGE_SIZE-1))||
      (uintptr_t)m->cpu>UINTPTR_MAX-bytes)return 0;
   volatile uint8_t*p=m->cpu;
   for(size_t j=0;j<bytes;j++)p[j]=0;
   return 1;
  }
 }
 return 0;
}
static struct iwl_boot_window window(const struct iwl8265_native_dma*m,size_t at,size_t n){
 return (struct iwl_boot_window){(uint8_t*)m->cpu+at,m->base+at,n};
}
static int prepare(void*ctx,struct iwl_boot_buffers*out){
 struct iwl8265_native_dma*m=ctx;
 if(!reserve(m,DMA_BYTES,PAGE_SIZE))return 0;
 out->rx=window(m,0,IWL_RX_BYTES);
 out->stage=window(m,IWL_RX_BYTES,IWL8265_CHUNK_MAX);
 return 1;
}
static int expose(void*ctx){
 struct iwl8265_native_dma*m=ctx;
 if(!m->base||m->live||dmar_guard_identity(m->dmar,m->regs,m->ctx)!=DMAR_IDENTITY)return 0;
 m->live=1;return 1;
}
static int retire(struct iwl8265_native_dma*m,int idle,size_t bytes){
 if(!m->base)return 1;
 if((m->live&&!idle)||!phys_free(m->mem,m->base,bytes/PAGE_SIZE))return 0;
 m->base=0;m->cpu=0;m->live=0;return 1;
}
static int release(void*ctx,int idle){return retire(ctx,idle,DMA_BYTES);}
enum iwl8265_boot_result iwl8265_native_boot_once(
 struct iwl8265_native_dma*m,const struct iwl8265_boot_ops*ops,const void*fw,size_t size){
 if(!m||!m->mem||!m->dmar||!m->regs||!m->view||m->base||m->live||m->consumed)
  return IWL_BOOT_REJECTED;
 const struct iwl_boot_memory memory={m,prepare,expose,release};
 return iwl8265_boot_run(&memory,ops,fw,size);
}
#ifdef VORAMNIA_8265_COMMAND_LAB
static int command_prepare(void*ctx,struct iwl8265_init_windows*out){
 struct iwl8265_native_dma*m=ctx;
 if(!reserve(m,IWL_NATIVE_COMMAND_BYTES,PAGE_SIZE))return 0;
 out->rx=window(m,0,IWL_INIT_RX_BYTES);
 out->stage=window(m,IWL_NATIVE_COMMAND_STAGE,IWL8265_CHUNK_MAX);
 out->tx=window(m,IWL_NATIVE_COMMAND_TX,IWL_CMD_ARENA_BYTES);
 out->byte_count=window(m,IWL_NATIVE_COMMAND_BC,IWL_CMD_BC_BYTES);
 return 1;
}
static int command_release(void*ctx,int idle){return retire(ctx,idle,IWL_NATIVE_COMMAND_BYTES);}
enum iwl_init_session_result iwl8265_native_init_once(struct iwl8265_native_dma*m,
 struct iwl8265_init_session*s,const struct iwl8265_init_ops*ops,const void*fw,size_t size,
 struct iwl8265_scan_board*board){
 if(!m||!m->mem||!m->dmar||!m->regs||!m->view||m->base||m->live||m->consumed)
  return IWL_INIT_REJECTED;
 const struct iwl8265_init_memory memory={m,command_prepare,expose,command_release};
 return iwl8265_init_session_run(s,&memory,ops,fw,size,board);
}
#endif
#ifdef VORAMNIA_8265_RUNTIME_LAB
static int runtime_prepare(void*ctx,struct iwl8265_runtime_windows*out){
 struct iwl8265_native_dma*m=ctx;
 if(!reserve(m,IWL_NATIVE_RUNTIME_BYTES,IWL_PG_BLOCK))return 0;
 out->cmd.rx=window(m,0,IWL_INIT_RX_BYTES);
 out->cmd.stage=window(m,IWL_NATIVE_COMMAND_STAGE,IWL8265_CHUNK_MAX);
 out->cmd.tx=window(m,IWL_NATIVE_COMMAND_TX,IWL_CMD_RT_BYTES);
 out->cmd.byte_count=window(m,IWL_NATIVE_RUNTIME_BC,IWL_CMD_BC_BYTES);
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++){
  const size_t bytes=i?IWL_PG_BLOCK:IWL_PG_PAGE;
  const size_t at=i?IWL_NATIVE_RUNTIME_BLOCKS+(i-1u)*IWL_PG_BLOCK:IWL_NATIVE_RUNTIME_CSS;
  const struct iwl_boot_window v=window(m,at,bytes);
  out->paging[i]=(struct iwl_pg_dma){v.host,v.bus,v.bytes};
 }
 return 1;
}
static int runtime_release(void*ctx,int idle){return retire(ctx,idle,IWL_NATIVE_RUNTIME_BYTES);}
enum iwl_runtime_result iwl8265_native_runtime_once(struct iwl8265_native_dma*m,
 struct iwl8265_runtime_session*rt,struct iwl8265_init_session*init,
 const struct iwl8265_init_ops*ops,const void*fw,size_t size){
 if(!m||!m->mem||!m->dmar||!m->regs||!m->view||m->base||m->live||m->consumed)
  return IWL_RT_REJECTED;
 const struct iwl8265_runtime_memory memory={m,runtime_prepare,expose,runtime_release};
 return iwl8265_runtime_run(rt,init,&memory,ops,fw,size);
}
#endif
