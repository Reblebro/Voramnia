#include "iwl8265_native_cmd_policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define BUS UINT64_C(0x18010000)
#define PAGES (IWL_NATIVE_COMMAND_BYTES/PAGE_SIZE)
#ifdef VORAMNIA_8265_RUNTIME_LAB
static _Alignas(IWL_PG_BLOCK) uint8_t arena[IWL_NATIVE_RUNTIME_BYTES];
static unsigned testing_runtime;
#else
static _Alignas(4096) uint8_t arena[IWL_NATIVE_COMMAND_BYTES];
#endif
static struct iwl8265_native_dma dma;
static struct iwl8265_init_session session;
static struct physmem mem;
static struct dmar_guard guard;
static unsigned view_calls,reads,case_id;
enum { OK, QUARANTINE, NO_PAGES, BAD_VIEW, TRANSLATION_ON, TRANSLATION_CHANGED, WARM_RESERVED, ABOVE_4G };
static int read_regs(void*ctx,uint64_t a,unsigned off,uint32_t*v){
 assert(ctx==&dma&&a==0xfed90000u);
 if(off==0)*v=0x10;
 else if(off==8)*v=0;
 else{
  assert(off==0x1c);
  ++reads;
  *v=case_id==TRANSLATION_ON||(case_id==TRANSLATION_CHANGED&&reads>2)?UINT32_C(0x80000000):0;
 }
 return 1;
}
static void*view(void*ctx,uint64_t a,size_t bytes){
 size_t expected=IWL_NATIVE_COMMAND_BYTES;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(testing_runtime)expected=IWL_NATIVE_RUNTIME_BYTES;
#endif
 assert(ctx==&dma&&a==BUS&&bytes==expected&&!view_calls++);
 return case_id==BAD_VIEW?0:arena;
}
enum iwl8265_boot_result iwl8265_boot_run(const struct iwl_boot_memory*m,
 const struct iwl8265_boot_ops*ops,const void*fw,size_t len){
 (void)m;(void)ops;(void)fw;(void)len;assert(0);return IWL_BOOT_REJECTED;
}
enum iwl_init_session_result iwl8265_init_session_run(struct iwl8265_init_session*s,
 const struct iwl8265_init_memory*m,const struct iwl8265_init_ops*o,
 const void*fw,size_t len,struct iwl8265_scan_board*board){
 (void)o;(void)fw;(void)len;(void)board;
 assert(s==&session&&!s->consumed);s->consumed=1;
 struct iwl8265_init_windows w={0};
 if(!m->prepare(m->ctx,&w)){
  assert(!dma.live&&m->release(m->ctx,1));
  return IWL_INIT_DMA_UNAVAILABLE;
 }
 assert(dma.base==BUS&&!dma.live&&mem.owned_count==1&&mem.owned[0].pages==PAGES);
 assert(w.rx.host==arena&&w.rx.bus==BUS&&w.rx.bytes==IWL_INIT_RX_BYTES);
 assert(w.stage.host==arena+IWL_NATIVE_COMMAND_STAGE&&w.stage.bus==BUS+IWL_NATIVE_COMMAND_STAGE&&w.stage.bytes==IWL8265_CHUNK_MAX);
 assert(w.tx.host==arena+IWL_NATIVE_COMMAND_TX&&w.tx.bus==BUS+IWL_NATIVE_COMMAND_TX&&w.tx.bytes==IWL_CMD_ARENA_BYTES);
 assert(w.byte_count.host==arena+IWL_NATIVE_COMMAND_BC&&w.byte_count.bus==BUS+IWL_NATIVE_COMMAND_BC&&w.byte_count.bytes==IWL_CMD_BC_BYTES);
 assert(IWL_NATIVE_COMMAND_WARM==IWL_NATIVE_COMMAND_STAGE+IWL8265_CHUNK_MAX);
 assert(IWL_NATIVE_COMMAND_TX==IWL_NATIVE_COMMAND_WARM+PAGE_SIZE);
 for(size_t i=0;i<IWL_NATIVE_COMMAND_BYTES;i++)assert(arena[i]==0);
 if(!m->expose(m->ctx)){
  assert(case_id==TRANSLATION_CHANGED&&!dma.live&&m->release(m->ctx,1));
  return IWL_INIT_DMA_UNAVAILABLE;
 }
 assert(dma.live&&!m->release(m->ctx,0));
 if(case_id==QUARANTINE)return IWL_INIT_QUARANTINED;
 assert(m->release(m->ctx,1)&&!dma.base&&!dma.live&&!mem.owned_count);
 return IWL_INIT_BOARD_READY;
}
static void scenario(unsigned id,enum iwl_init_session_result expected){
 case_id=id;view_calls=reads=0;session.consumed=0;memset(arena,0x5a,sizeof arena);
 guard=(struct dmar_guard){.regs={0xfed90000},.reserved={{BUS-0x10000,BUS}},
                           .units=1,.regions=1,.valid=1,.segment0_covered=1};
 mem=(struct physmem){.free={{BUS-0x10000,PAGES+16}},.count=1,.total_pages=PAGES+16,.free_pages=PAGES+16};
 if(id==NO_PAGES){mem.free[0].pages--;mem.total_pages--;mem.free_pages--;}
 if(id==ABOVE_4G)mem.free[0].base=UINT64_C(0x100000000);
 if(id==WARM_RESERVED){
  guard.reserved[1]=(struct dmar_region){BUS+IWL_NATIVE_COMMAND_WARM,BUS+IWL_NATIVE_COMMAND_WARM+PAGE_SIZE};
  guard.regions=2;
 }
 dma=(struct iwl8265_native_dma){.mem=&mem,.dmar=&guard,.regs=read_regs,.view=view,.ctx=&dma};
 struct iwl8265_scan_board board={0};
 struct iwl8265_init_ops ops={0};
 assert(iwl8265_native_init_once(&dma,&session,&ops,0,0,&board)==expected);
 if(id==BAD_VIEW||id==TRANSLATION_CHANGED||id==OK||id==QUARANTINE)assert(view_calls==1);
 else assert(!view_calls);
 if(id==QUARANTINE){
  assert(dma.live&&dma.base==BUS&&mem.owned_count==1&&mem.free_pages+PAGES==mem.total_pages);
  assert(iwl8265_native_init_once(&dma,&session,&ops,0,0,&board)==IWL_INIT_REJECTED);
 }else assert(!dma.live&&!dma.base&&!mem.owned_count&&mem.free_pages==mem.total_pages);
}
#ifdef VORAMNIA_8265_RUNTIME_LAB
#define RT_PAGES (IWL_NATIVE_RUNTIME_BYTES/PAGE_SIZE)
enum iwl_runtime_result iwl8265_runtime_run(struct iwl8265_runtime_session*rt,
 struct iwl8265_init_session*s,const struct iwl8265_runtime_memory*m,
 const struct iwl8265_init_ops*o,const void*fw,size_t n){
 (void)rt;(void)o;(void)fw;(void)n;assert(s==&session);
 struct iwl8265_runtime_windows w={0};
 if(!m->prepare(m->ctx,&w)){
  assert(!dma.live&&m->release(m->ctx,1));return IWL_RT_NO_DMA;
 }
 assert(dma.base==BUS&&mem.owned_count==1&&mem.owned[0].pages==RT_PAGES);
 assert(w.cmd.tx.bus==BUS+IWL_NATIVE_COMMAND_TX&&w.cmd.tx.bytes==IWL_CMD_RT_BYTES);
 assert(w.cmd.byte_count.bus==BUS+IWL_NATIVE_RUNTIME_BC);
 assert(w.paging[0].bus==BUS+IWL_NATIVE_RUNTIME_CSS&&w.paging[0].bytes==IWL_PG_PAGE);
 for(unsigned i=1;i<IWL_PG_WINDOWS;i++){
  const size_t offset=IWL_NATIVE_RUNTIME_BLOCKS+(i-1)*IWL_PG_BLOCK;
  assert(w.paging[i].bus==BUS+offset&&w.paging[i].host==arena+offset&&
         !(w.paging[i].bus&(IWL_PG_BLOCK-1u))&&w.paging[i].bytes==IWL_PG_BLOCK);
 }
 for(size_t i=0;i<IWL_NATIVE_RUNTIME_BYTES;i++)assert(!arena[i]);
 if(!m->expose(m->ctx)){
  assert(m->release(m->ctx,1));return IWL_RT_NO_DMA;
 }
 assert(!m->release(m->ctx,0));
 if(case_id==QUARANTINE)return IWL_RT_QUARANTINE;
 assert(m->release(m->ctx,1));
 return IWL_RT_REPLAYED;
}
static void rt_allocator(unsigned which,enum iwl_runtime_result expected){
 testing_runtime=1;case_id=which;view_calls=reads=0;memset(arena,0x55,sizeof arena);
 guard=(struct dmar_guard){.regs={0xfed90000},.reserved={{BUS-0x7000,BUS-0x1000}},
                           .units=1,.regions=1,.valid=1,.segment0_covered=1};
 mem=(struct physmem){.free={{BUS-0x7000,RT_PAGES+7}},.count=1,.total_pages=RT_PAGES+7,.free_pages=RT_PAGES+7};
 if(which==NO_PAGES){mem.free[0].pages--;mem.total_pages--;mem.free_pages--;}
 dma=(struct iwl8265_native_dma){.mem=&mem,.dmar=&guard,.regs=read_regs,.view=view,.ctx=&dma};
 struct iwl8265_runtime_session rt={0};
 const struct iwl8265_init_ops ops={0};
 assert(iwl8265_native_runtime_once(&dma,&rt,&session,&ops,0,0)==expected);
 if(which==QUARANTINE)assert(dma.live&&mem.owned_count==1&&mem.free_pages+RT_PAGES==mem.total_pages);
 else assert(!dma.live&&!mem.owned_count&&mem.free_pages==mem.total_pages);
}
#endif
int main(void){
 scenario(OK,IWL_INIT_BOARD_READY);
 scenario(QUARANTINE,IWL_INIT_QUARANTINED);
 for(unsigned i=NO_PAGES;i<=ABOVE_4G;i++)scenario(i,IWL_INIT_DMA_UNAVAILABLE);
 assert(iwl_native_cmd_scheduler(0x404000)&&iwl_native_cmd_scheduler(0x804000));
 assert(!iwl_native_cmd_scheduler(0x600000)&&!iwl_native_cmd_scheduler(0x467ffc)&&
        !iwl_native_cmd_scheduler(0x817ffc)&&!iwl_native_cmd_scheduler(UINT32_MAX));
 assert(iwl_native_cmd_write_reg(BUS,0x19d0,(BUS+IWL_NATIVE_COMMAND_TX)>>8));
 assert(!iwl_native_cmd_write_reg(BUS,0x19d0,BUS>>8)&&!iwl_native_cmd_write_reg(BUS,0x19d4,BUS>>8));
 assert(!iwl_native_cmd_write_reg(BUS,0x1dc0,0x80000008u)&&!iwl_native_cmd_write_reg(BUS,0x460,0x100));
 assert(!iwl_native_cmd_write_reg(BUS,0x410,0x600000)&&!iwl_native_cmd_write_reg(BUS,0x410,0x800002));
 assert(!iwl_native_cmd_write_reg(BUS,0x1bc8,9)&&!iwl_native_cmd_write_reg(BUS,0x1bc8,136));
 assert(iwl_native_cmd_read_reg(0x1eb0)&&!iwl_native_cmd_read_reg(0x1eb4));
#ifdef VORAMNIA_8265_RUNTIME_LAB
 rt_allocator(OK,IWL_RT_REPLAYED);
 rt_allocator(NO_PAGES,IWL_RT_NO_DMA);
 rt_allocator(TRANSLATION_CHANGED,IWL_RT_NO_DMA);
 rt_allocator(QUARANTINE,IWL_RT_QUARANTINE);
 puts("PASS: native regular-firmware paging alignment, short RAM, remapping change and full lease quarantine");
#endif
 puts("PASS: native command lease layouts, VT-d and RAM rejection, retained quarantine, BAR and SRAM bounds");
}
