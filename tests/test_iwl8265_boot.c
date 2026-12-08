#include "iwl8265_boot.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum { CASE_OK, CASE_OWNED, CASE_NO_DMA, CASE_START, CASE_STALE, CASE_TIMEOUT,
       CASE_BAD_RX, CASE_RFKILL, CASE_QUARANTINE, CASE_SHORT_MAP };
_Alignas(4096) static unsigned char rx[IWL_RX_BYTES],staging[IWL8265_CHUNK_MAX];
static unsigned char blob[IWL8265_LIMIT];
static unsigned kind,preflight_calls,allocs,maps,unmaps,frees,start_calls,xfer_calls,polls,stop_calls;
static unsigned phase,sections;
static unsigned allocated,live;
static status alloc(struct pci_io*p,unsigned a,unsigned m,size_t n,void**v,uint64_t attr){
 (void)p;assert(a==0&&m==4&&attr==0&&!live);allocs++;
 if(kind==CASE_NO_DMA&&allocs==2)return 1;
 if(n==IWL_RX_BYTES/4096){*v=rx;allocated|=1;}
 else{assert(n==IWL8265_CHUNK_MAX/4096);*v=staging;allocated|=2;}
 return 0;
}
static status map(struct pci_io*p,unsigned op,void*h,size_t*n,uint64_t*bus,void**cookie){
 (void)p;assert(op==2&&!live);maps++;
 assert(*n==(h==rx?sizeof rx:sizeof staging));
 *bus=h==rx?0x18000000:0x18101000;
 *cookie=h;
 if(kind==CASE_SHORT_MAP&&maps==2)*n-=4096;
 return 0;
}
static status unmap(struct pci_io*p,void*v){
 (void)p;assert(v==rx||v==staging);assert(!live);unmaps++;return 0;
}
static status free_pages(struct pci_io*p,size_t n,void*h){
 (void)p;(void)n;assert(!live&&allocated);
 allocated&=~(h==rx?1u:2u);frees++;return 0;
}
static int preflight(void*ctx){(void)ctx;preflight_calls++;return kind!=CASE_OWNED;}
static int start(void*ctx,const struct iwl8265_rx_layout*r){
 (void)ctx;assert(allocated==3&&r->posted==248&&r->descriptor_reg==0x180000);
 live=1;start_calls++;phase=1;return kind!=CASE_START;
}
static int transfer(void*ctx,const struct iwl8265_chunk*c,const struct iwl8265_fh_write*w,uint32_t*ack){
 (void)ctx;assert(live&&phase==c->cpu&&c->ticket==xfer_calls+1);
 assert(w[2].value==0x18101000&&w[3].value==c->length);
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
 if(kind==CASE_BAD_RX){rx[IWL_RX_STATUS]=249;return 1;}
 /* Real-shaped notification, ignored until the mock device completes RX. */
 uint8_t*p=rx+4096;
 p[0]=68;p[4]=1;p[7]=0x80;p[8]=0xfe;p[9]=0xca;p[10]=kind==CASE_RFKILL;
 if(polls==3)rx[IWL_RX_STATUS]=1;
 return 1;
}
static int stop(void*ctx){
 (void)ctx;assert(live);stop_calls++;
 if(kind==CASE_QUARANTINE)return 0;
 live=0;return 1;
}
static struct pci_io pci={.map=map,.unmap=unmap,.alloc_buffer=alloc,.free_buffer=free_pages};
static const struct iwl8265_boot_ops ops={
 .preflight=preflight,.start_rx=start,.transfer=transfer,.section=section,
 .cpu_done=cpu_done,.sync_rx=sync_rx,.stop=stop
};
static void test(size_t size,unsigned which,enum iwl8265_boot_result expected){
 struct iwl8265_boot_session s={0};
 kind=which;assert(!allocated&&!live);
 preflight_calls=allocs=maps=unmaps=frees=start_calls=xfer_calls=polls=stop_calls=phase=sections=0;
 assert(iwl8265_boot_once(&s,&pci,&ops,blob,size)==expected);
 assert(preflight_calls==1);
 if(expected==IWL_BOOT_ALIVE)assert(xfer_calls==11&&polls==3);
 if(expected==IWL_BOOT_NOT_OWNED)assert(!allocs&&!start_calls);
 if(expected==IWL_BOOT_NO_DMA)assert(allocated==0&&!start_calls&&!stop_calls);
 if(expected==IWL_BOOT_START_FAILED)assert(start_calls==1&&!xfer_calls);
 if(expected==IWL_BOOT_TRANSFER_FAILED)assert(xfer_calls==1&&!polls);
 if(expected==IWL_BOOT_ALIVE_TIMEOUT)assert(polls==500);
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
  IWL_BOOT_RX_RADIO_BLOCKED,IWL_BOOT_QUARANTINED,IWL_BOOT_NO_DMA
 };
 for(unsigned k=0;k<sizeof expectation/sizeof expectation[0];k++)test(n,k,expectation[k]);
 puts("PASS: pinned 8265 init transfers and ALIVE in a fake transport; reject stale ACKs, unsafe teardown, and missing DMA");
}
