#include "iwl8265_boot.h"
#include "iwl8265_native_dma.h"
#include "iwl8265_legacy_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum { CASE_OK, CASE_OWNED, CASE_NO_DMA, CASE_START, CASE_STALE, CASE_TIMEOUT,
       CASE_BAD_RX, CASE_RFKILL, CASE_QUARANTINE, CASE_SHORT_MAP, CASE_LATE_ALIVE, CASE_BAD_CLOCK };
_Alignas(4096) static struct {unsigned char receive[IWL_RX_BYTES],stage[IWL8265_CHUNK_MAX],warm[PAGE_SIZE];} buffer;
#define receive_buf buffer.receive
#define staging buffer.stage
_Static_assert(sizeof buffer==IWL_NATIVE_DMA_BYTES,"matches contiguous native allocation");
_Static_assert(offsetof(__typeof__(buffer),warm)==IWL_NATIVE_WARM_OFFSET,"warm is separate from RX and staging");
static unsigned char blob[IWL8265_LIMIT];
static unsigned kind,preflight_calls,allocs,maps,unmaps,frees,start_calls,xfer_calls,polls,stop_calls;
static unsigned phase,sections;
static unsigned allocated,live;
static struct iwl8265_native_dma* native;
static uint32_t native_cfg,native_status;
static unsigned native_published,native_doorbell;
static int rx_reg_read(void*ctx,uint32_t reg,uint32_t*v){
 (void)ctx;assert(reg==0x1c00||reg==0x1c44||reg==0x1bc4||reg==0x1bc0||reg==0x1bc8);
 *v=reg==0x1c00?native_cfg:reg==0x1c44?native_status:reg==0x1bc4?0x180000:reg==0x1bc0?0x1800040:0;return 1;
}
static int rx_reg_write(void*ctx,uint32_t reg,uint32_t v){
 (void)ctx;assert(native&&native->live);
 if(reg==0x1c00){
  if(v)assert(native_published&&!native_doorbell);
  native_cfg=v;native_status=v?0:1u<<24;
 }
 if(reg==0x1bc8&&v){assert(v==IWL_RX_POST&&native_cfg);native_doorbell++;}
 return 1;
}
static int rx_reg_wait(void*ctx,unsigned us){(void)ctx;assert(us==10);return 1;}
static int rx_publish(void*ctx){(void)ctx;assert(!native_cfg&&!native_doorbell);native_published++;return 1;}
static const struct iwl8265_rx_io rx_ops={0,0x2000,rx_reg_read,rx_reg_write,rx_reg_wait,rx_publish};
static status alloc(struct pci_io*p,unsigned a,unsigned m,size_t n,void**v,uint64_t attr){
 (void)p;assert(a==0&&m==4&&attr==0&&!live);allocs++;
 if(kind==CASE_NO_DMA&&allocs==2)return 1;
 if(n==IWL_RX_BYTES/4096){*v=receive_buf;allocated|=1;}
 else{assert(n==IWL8265_CHUNK_MAX/4096);*v=staging;allocated|=2;}
 return 0;
}
static status map(struct pci_io*p,unsigned op,void*h,size_t*n,uint64_t*bus,void**cookie){
 (void)p;assert(op==2&&!live);maps++;
 assert(*n==(h==receive_buf?sizeof receive_buf:sizeof staging));
 *bus=h==receive_buf?0x18000000:0x18009000;
 *cookie=h;
 if(kind==CASE_SHORT_MAP&&maps==2)*n-=4096;
 return 0;
}
static status unmap(struct pci_io*p,void*v){
 (void)p;assert(v==receive_buf||v==staging);assert(!live);unmaps++;return 0;
}
static status free_pages(struct pci_io*p,size_t n,void*h){
 (void)p;(void)n;assert(!live&&allocated);
 allocated&=~(h==receive_buf?1u:2u);frees++;return 0;
}
static int preflight(void*ctx){(void)ctx;preflight_calls++;return kind!=CASE_OWNED;}
static int start(void*ctx,const struct iwl8265_rx_layout*r){
 (void)ctx;assert((native?(native->live&&native->mem->owned_count==1):allocated==3)&&
                 r->posted==IWL_RX_POST&&r->descriptor_reg==0x180000);
 if(native){
  for(unsigned i=0;i<PAGE_SIZE;i++)assert(buffer.warm[i]==0);
  assert(native->mem->owned[0].pages==IWL_NATIVE_DMA_BYTES/PAGE_SIZE);
  assert(iwl8265_legacy_rx_start(&rx_ops,r)&&native_doorbell==1);
 }
 live=1;start_calls++;phase=1;return kind!=CASE_START;
}
static int transfer(void*ctx,const struct iwl8265_chunk*c,const struct iwl8265_fh_write*w,uint32_t*ack){
 (void)ctx;assert(live&&phase==c->cpu&&c->ticket==xfer_calls+1);
 assert(w[2].value==0x18009000&&w[3].value==c->length);
 assert(!memcmp(blob+c->source,staging,c->length));
 assert(c->extended==(c->destination>=0x40000u&&c->destination<0x58000u));
 xfer_calls++;
 *ack=kind==CASE_STALE?c->ticket+1:c->ticket;
 return 1;
}
static int section(void*ctx,unsigned cpu,unsigned number){
 (void)ctx;assert(cpu==phase&&number==++sections);return 1;
}
static int cpu_done(void*ctx,unsigned cpu){
 (void)ctx;assert(cpu==phase&&sections==(cpu==1?5u:4u));phase++;sections=0;return 1;
}
static int sync_rx(void*ctx,unsigned us){
 (void)ctx;assert(phase==3&&us==1000);polls++;
 if(kind==CASE_TIMEOUT)return 1;
 if(kind==CASE_BAD_RX){receive_buf[IWL_RX_STATUS]=IWL_RX_POST+1;return 1;}
 /* Real-shaped notification, ignored until the mock device completes RX. */
 uint8_t*p=receive_buf+4096;
 p[0]=68;p[4]=1;p[7]=0x80;p[8]=0xfe;p[9]=0xca;p[10]=kind==CASE_RFKILL;
 if(polls==(kind==CASE_LATE_ALIVE?2000u:725u))receive_buf[IWL_RX_STATUS]=1;
 return 1;
}
static int wait_begin(void*ctx,unsigned us){
 (void)ctx;assert(us==IWL_FW_ALIVE_US&&!polls);return 1;
}
static enum iwl_wait_state wait_poll(void*ctx,int force){
 (void)ctx;assert(force);
 if(kind==CASE_BAD_CLOCK&&polls==2)return IWL_WAIT_CLOCK;
 return polls<IWL_FW_ALIVE_US/IWL_FW_ALIVE_STEP?IWL_WAIT_READY:IWL_WAIT_TIMEOUT;
}
static int stop(void*ctx){
 (void)ctx;assert(live);stop_calls++;
 if(kind==CASE_QUARANTINE)return 0;
 if(native&&!iwl8265_legacy_rx_stop(&rx_ops))return 0;
 live=0;return 1;
}
static struct pci_io pci={.map=map,.unmap=unmap,.alloc_buffer=alloc,.free_buffer=free_pages};
static const struct iwl8265_boot_ops ops={
 .preflight=preflight,.start_rx=start,.transfer=transfer,.section=section,
 .cpu_done=cpu_done,.sync_rx=sync_rx,.stop=stop,.wait={wait_begin,wait_poll}
};
static unsigned checks,flip,active,wrong_view;
static int reg_read(void*unused,uint64_t address,unsigned off,uint32_t*v){
 (void)unused;assert(address==0xfed90000u&&(off==0||off==8||off==0x1c));
 if(off==0)*v=0x10;
 else if(off==8)*v=0;
 else{checks++;*v=active||(flip&&checks>2)?1u<<31:0;}
 return 1;
}
static void* view(void*unused,uint64_t addr,size_t size){
 (void)unused;assert(addr==0x18000000&&size==sizeof buffer);
 return wrong_view?0:&buffer;
}
static void test_native(size_t size,unsigned scenario,enum iwl8265_boot_result expected){
 struct dmar_guard guard={.regs={0xfed90000},.reserved={{0x17ff0000,0x18000000}},
                          .units=1,.regions=1,.valid=1,.segment0_covered=1};
 struct physmem mem={.free={{0x17ff0000,700}},.count=1,.total_pages=700,.free_pages=700};
 struct iwl8265_native_dma m={.mem=&mem,.dmar=&guard,.regs=reg_read,.view=view};
 native=&m;
 native_cfg=native_doorbell=native_published=0;native_status=1u<<24;
 kind=scenario;checks=live=preflight_calls=start_calls=xfer_calls=polls=stop_calls=phase=sections=0;
 active=scenario==20;flip=scenario==21;wrong_view=scenario==22;
 if(scenario==23)mem.free[0].base=1ull<<32;
 if(scenario==24)guard.require_translation=1;
 if(scenario==25)guard.valid=0;
 if(scenario==26){mem.free[0].base=0xffff0000u;} /* Extent would straddle 4 GiB. */
 if(scenario==27)guard.segment0_covered=0;
 if(scenario==28){
  /* Only the newly added page is reserved. No way to fit to either side. */
  guard.reserved[0].begin=0x18000000+IWL_NATIVE_WARM_OFFSET;
  guard.reserved[0].end=0x18000000+IWL_NATIVE_DMA_BYTES;
  mem.free[0]=(struct mem_range){0x18000000,IWL_NATIVE_DMA_BYTES/PAGE_SIZE};
  mem.free_pages=mem.total_pages=IWL_NATIVE_DMA_BYTES/PAGE_SIZE;
 }
 memset(buffer.warm,0x7d,sizeof buffer.warm);
 assert(iwl8265_native_boot_once(&m,&ops,blob,size)==expected);
 assert(preflight_calls==1);
 if(expected==IWL_BOOT_ALIVE)assert(xfer_calls==11&&polls==725&&stop_calls==1);
 if(expected==IWL_BOOT_ALIVE_TIMEOUT)assert(polls==2000&&stop_calls==1);
 if(expected==IWL_BOOT_TRANSFER_FAILED)assert(xfer_calls==1&&stop_calls==1);
 if(expected==IWL_BOOT_NO_DMA)assert(!start_calls&&!stop_calls);
 if(expected==IWL_BOOT_QUARANTINED){
  assert(live&&m.live&&m.base==0x18000000&&mem.owned_count==1&&mem.free_pages<700);
  assert(iwl8265_native_boot_once(&m,&ops,blob,size)==IWL_BOOT_REJECTED);
 }else{
  assert(!live&&!m.live&&!m.base&&mem.owned_count==0&&mem.count==1&&mem.free_pages==mem.total_pages);
 }
 /* Disposal is the simulated power cycle, not a hardware release. */
 live=0;native=0;
}
static void test(size_t size,unsigned which,enum iwl8265_boot_result expected){
 struct iwl8265_boot_session s={0};
 kind=which;assert(!allocated&&!live);
 preflight_calls=allocs=maps=unmaps=frees=start_calls=xfer_calls=polls=stop_calls=phase=sections=0;
 assert(iwl8265_boot_once(&s,&pci,&ops,blob,size)==expected);
 assert(preflight_calls==1);
 if(expected==IWL_BOOT_ALIVE)assert(xfer_calls==11&&polls==725);
 if(expected==IWL_BOOT_NOT_OWNED)assert(!allocs&&!start_calls);
 if(expected==IWL_BOOT_NO_DMA)assert(allocated==0&&!start_calls&&!stop_calls);
 if(expected==IWL_BOOT_START_FAILED)assert(start_calls==1&&!xfer_calls);
 if(expected==IWL_BOOT_TRANSFER_FAILED)assert(xfer_calls==1&&!polls);
 if(expected==IWL_BOOT_ALIVE_TIMEOUT)assert(polls==2000);
 if(expected==IWL_BOOT_QUARANTINED){
  assert(live&&s.rx.hardware_live&&s.stage.hardware_live&&!unmaps&&!frees);
  assert(iwl8265_boot_once(&s,&pci,&ops,blob,size)==IWL_BOOT_REJECTED);
  live=0;
  assert(efi_dma_release(&s.stage,1)&&efi_dma_release(&s.rx,1));
 }else if(start_calls)assert(stop_calls==1&&frees==2&&unmaps==2);
 assert(!s.rx.pci&&!s.stage.pci&&!allocated);
}
int main(int argc,char**argv){
 struct iwl8265_boot_session s={0};
 assert(iwl8265_boot_once(&s,&pci,&ops,blob,2432528)==IWL_BOOT_REJECTED&&!preflight_calls&&!allocs);
 if(argc!=2){puts("PASS: untrusted firmware rejected before device or DMA access");return 0;}
 FILE*f=fopen(argv[1],"rb");assert(f);
 size_t n=fread(blob,1,sizeof blob,f);assert(fgetc(f)==EOF);fclose(f);
 const enum iwl8265_boot_result expectation[]={
  IWL_BOOT_ALIVE,IWL_BOOT_NOT_OWNED,IWL_BOOT_NO_DMA,IWL_BOOT_START_FAILED,
  IWL_BOOT_TRANSFER_FAILED,IWL_BOOT_ALIVE_TIMEOUT,IWL_BOOT_BAD_RX,
  IWL_BOOT_RX_RADIO_BLOCKED,IWL_BOOT_QUARANTINED,IWL_BOOT_NO_DMA,IWL_BOOT_ALIVE_TIMEOUT,IWL_BOOT_BAD_RX
 };
 for(unsigned k=0;k<sizeof expectation/sizeof expectation[0];k++)test(n,k,expectation[k]);
 test_native(n,CASE_OK,IWL_BOOT_ALIVE);
 test_native(n,CASE_TIMEOUT,IWL_BOOT_ALIVE_TIMEOUT);
 test_native(n,CASE_STALE,IWL_BOOT_TRANSFER_FAILED);
 test_native(n,CASE_QUARANTINE,IWL_BOOT_QUARANTINED);
 for(unsigned k=20;k<=28;k++)test_native(n,k,IWL_BOOT_NO_DMA);
 puts("PASS: native allocation with real pinned INIT skipped reserved RAM; fake ALIVE and cleanup verified");
 puts("PASS: pinned 8265 init transfers and ALIVE in a fake transport; reject stale ACKs, unsafe teardown, and missing DMA");
}
