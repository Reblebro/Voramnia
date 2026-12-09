#include "native_init_trial.h"
#include "io.h"

#include "uefi_8265_firmware.h"
enum { P_MEM=2, P_BME=4, P_INTX_OFF=0x400 };
struct trial {
 const struct iwl_native_seed*seed;
 const struct vm*vm;
 struct iwl8265_native_dma dma;
 struct native_wifi_timer timer;
 struct iwl8265_link link;
 struct iwl8265_link_io link_io;
 struct iwl8265_fh fh;
 struct iwl8265_fh_io fh_io;
 struct iwl_native_pci_errors pci_before;
 unsigned pci_before_ok,pci_faults;
};
static uint32_t config_addr(uint8_t b,uint8_t s,uint8_t f,uint8_t reg){
 return 0x80000000u|((uint32_t)b<<16)|((uint32_t)s<<11)|((uint32_t)f<<8)|(reg&0xfcu);
}
static uint32_t cfg_read(void*unused,uint8_t b,uint8_t s,uint8_t f,uint8_t reg){
 (void)unused;
 const uint32_t saved=inl(0xcf8);
 outl(0xcf8,config_addr(b,s,f,reg));
 const uint32_t v=inl(0xcfc);
 outl(0xcf8,saved);
 return v;
}
static int command(void*ctx,uint16_t*out){
 const struct trial*t=ctx;
 return iwl_native_command_state(t->seed,cfg_read,0,out);
}
static int change(void*ctx,uint16_t from,uint16_t to){
 const struct trial*t=ctx;
 const struct iwl_native_seed*s=t->seed;
 uint16_t now=0;
 if((from^to)&~(P_MEM|P_BME|P_INTX_OFF)||((to&P_BME)&&
    ((to&(P_MEM|P_INTX_OFF))!=(P_MEM|P_INTX_OFF)||!t->dma.live||
     t->link.stage!=IWL_LINK_MASTER))||!command(ctx,&now)||from!=now)return 0;
 const uint32_t saved=inl(0xcf8);
 outl(0xcf8,config_addr(s->bus,s->slot,s->function,4));
 const int same=inw(0xcfc)==from;
 if(same)outw(0xcfc,to); /* Leave adjacent W1C PCI Status untouched. */
 const int ok=same&&inw(0xcfc)==to;
 outl(0xcf8,saved);
 return ok;
}
/* Emergency containment changes ONLY our exact bus-master bit on the
 * still-identical PCI function; it doesn't claim the other state is safe. */
static int contain(void*ctx,uint16_t own,uint16_t off){
 const struct trial*t=ctx;
 const struct iwl_native_seed*s=t->seed;
 if((own^off)!=P_BME||!(own&P_BME)||!iwl_native_same_function(s,cfg_read,0))return 0;
 const uint32_t saved=inl(0xcf8);
 outl(0xcf8,config_addr(s->bus,s->slot,s->function,4));
 const uint16_t live=inw(0xcfc);
 if(live==own)outw(0xcfc,off);
 const int ok=(live==own||live==off)&&inw(0xcfc)==off;
 outl(0xcf8,saved);
 return ok;
}
static int register_address(struct trial*t,uint32_t reg,int writing,uint64_t*a){
 if(!iwl8265_init_register(reg,writing)||((reg>=0x400)&&!t->link.held))return 0;
 /* Exact command is re-checked at each lease, before/after DMA arm, and
    before every CSR operation when no MAC lease is held. */
 if(!t->link.held){
  uint16_t w=0;
  if(!command(t,&w)||w!=(t->link.armed?t->link.dma:t->link.pio)||
    (w&(P_MEM|P_INTX_OFF))!=(P_MEM|P_INTX_OFF))return 0;
 }
 uint64_t pa=0,flags=0;
 *a=t->seed->base+reg;
 return vm_lookup(t->vm,*a,&pa,&flags)&&pa==*a&&(flags&(VM_UC|VM_W))==(VM_UC|VM_W);
}
static int read_mmio(void*ctx,uint32_t reg,uint32_t*v){
 uint64_t at=0;
 if(!v||!register_address(ctx,reg,0,&at))return 0;
 *v=*(volatile const uint32_t*)(uintptr_t)at;
 return *v!=UINT32_MAX;
}
static int write_mmio(void*ctx,uint32_t reg,uint32_t v){
 uint64_t at=0;
 if(!register_address(ctx,reg,1,&at))return 0;
 *(volatile uint32_t*)(uintptr_t)at=v;
 return 1;
}
static int delay(void*ctx,unsigned us){
 struct trial*t=ctx;return native_wifi_delay(&t->timer,us);
}
static int publish(void*ctx){
 struct trial*t=ctx;
 if(!t->link.armed||!t->link.held||!t->dma.live)return 0;
 __asm__ volatile("mfence":::"memory");
 return 1;
}
static int dma_allowed(void*ctx){
 struct trial*t=ctx;
 return t->dma.live&&t->dma.base&&
        dmar_guard_identity(t->dma.dmar,t->dma.regs,t->dma.ctx)==DMAR_IDENTITY;
}
static int enter(void*ctx){struct trial*t=ctx;return iwl8265_link_enter(&t->link);}
static int leave(void*ctx){struct trial*t=ctx;return iwl8265_link_leave(&t->link);}
static int prph_read(void*ctx,uint32_t a,uint32_t*v){
 struct trial*t=ctx;return iwl8265_link_prph_read(&t->link,a,v);
}
static int prph_write(void*ctx,uint32_t a,uint32_t v){
 struct trial*t=ctx;return iwl8265_link_prph_write(&t->link,a,v);
}
static int bus_off(void*ctx){struct trial*t=ctx;return iwl8265_link_bus_off(&t->link);}
static int release(void*ctx){struct trial*t=ctx;return iwl8265_link_release(&t->link);}
static int preflight(void*ctx){
 const struct trial*t=ctx;
 return t->timer.kind&&t->seed&&t->dma.dmar;
}
static int start(void*ctx,const struct iwl8265_rx_layout*rx){
 struct trial*t=ctx;
 if(!t->dma.live||!t->dma.base||
    ((uint64_t)rx->descriptor_reg<<8)!=t->dma.base||
    !iwl8265_link_prepare(&t->link,&t->link_io))return 0;
 __asm__ volatile("mfence":::"memory"); /* Publish the pre-zeroed Keep Warm page before BME. */
 t->pci_before_ok=iwl_native_pci_snapshot(t->seed,cfg_read,0,&t->pci_before);
 if(!iwl8265_link_arm(&t->link,t->dma.base+IWL_NATIVE_WARM_OFFSET))return 0;
 t->link.stage=IWL_LINK_RX;
 t->fh.staging_bus=t->dma.base+IWL_RX_BYTES;
 return iwl8265_fh_start(&t->fh,rx);
}
static int transfer(void*ctx,const struct iwl8265_chunk*c,const struct iwl8265_fh_write*w,uint32_t*a){
 struct trial*t=ctx;
 t->link.stage=IWL_LINK_UPLOAD;
 const int ok=iwl8265_fh_transfer(&t->fh,c,w,a);
 if(!ok&&t->pci_before_ok){
  struct iwl_native_pci_errors after;
  if(iwl_native_pci_snapshot(t->seed,cfg_read,0,&after))
   t->pci_faults=iwl_native_pci_delta(&t->pci_before,&after);
 }
 return ok;
}
static int section(void*ctx,unsigned cpu,unsigned n){
 struct trial*t=ctx;return iwl8265_fh_section(&t->fh,cpu,n);
}
static int cpu_done(void*ctx,unsigned cpu){
 struct trial*t=ctx;return iwl8265_fh_cpu_done(&t->fh,cpu);
}
static int sync_rx(void*ctx,unsigned us){
 struct trial*t=ctx;
 t->link.stage=IWL_LINK_WAIT_REPLY;
 uint16_t cmd=0;
 uint32_t csr=0,fh=0;
 if(!delay(t,us)||!command(t,&cmd)||cmd!=t->link.dma||
    !read_mmio(t,8,&csr)||!read_mmio(t,16,&fh)||
    (csr&((1u<<29)|(1u<<25)|(1u<<6)))||(fh&(1u<<31)))return 0;
 __asm__ volatile("mfence":::"memory");
 return 1;
}
static int stop(void*ctx){
 struct trial*t=ctx;
 if(!t->link.io)return 1;
 if(t->link.armed){
  if(t->link.held){ /* Ownership may have changed; PCI containment still remains. */
   if(!leave(t)){(void)bus_off(t);return 0;}
  }
  return iwl8265_fh_stop(&t->fh);
 }
 /* No engine was programmed. A failed enable is not proof BME stayed off. */
 if(!bus_off(t))return 0;
 return release(t);
}

void native_init_run(const struct boot_info*b,struct pci_inventory*list,struct vm*v,struct physmem*m,
                     int config_ok,int own_paging,struct native_init_report*out){
 *out=(struct native_init_report){0};
 out->pci=config_ok?iwl_native_validate(&b->wlan,list,cfg_read,0):IWL_NATIVE_CONFIG_UNAVAILABLE;
 if(out->pci!=IWL_NATIVE_WINDOW_READY)return;
 struct iwl8265_native_platform platform={0};
 struct trial t;
 for(size_t i=0;i<sizeof t;i++)((volatile unsigned char*)&t)[i]=0;
 t.seed=&b->wlan;t.vm=v;
 const int prepared=iwl8265_platform_prepare(&platform,&t.dma,b,v,m,list,cfg_read,0,own_paging);
 out->dma=platform.policy;
 if(!prepared){
  if(out->dma==DMAR_IDENTITY)out->pci=IWL_NATIVE_BAD_MAPPING;
  return;
 }
 native_wifi_timer_init(&t.timer,b->acpi.wlan_pm);
 out->timer=t.timer.kind;
 if(!out->timer)return;
 for(unsigned off=0;off<8192;off+=4096)
  __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)b->wlan.base+off):"memory");
 t.link_io=(struct iwl8265_link_io){
  .rx={.ctx=&t,.bar_bytes=8192,.read=read_mmio,.write=write_mmio,.wait_us=delay,.publish_buffers=publish},
  .command=command,.change=change,.dma_allowed=dma_allowed,.contain=contain
 };
 t.fh_io=(struct iwl8265_fh_io){
  .rx=t.link_io.rx,.nic_enter=enter,.nic_leave=leave,.prph_read=prph_read,.prph_write=prph_write,
  .bus_master_clear=bus_off,.release_link=release
 };
 t.fh.io=&t.fh_io;
 const struct iwl8265_boot_ops ops={&t,preflight,start,transfer,section,cpu_done,sync_rx,stop};
 out->ran=1;
 out->result=iwl8265_native_boot_once(&t.dma,&ops,b->wlan_firmware,IWL8265_FIRMWARE_BYTES);
 out->stage=t.link.stage;
 out->chunks=t.fh.ticket;out->transfer=t.fh.phase;out->observations=t.fh.observations;
 out->faults=t.fh.faults;out->pci_faults=t.pci_faults;
}

void native_init_text(const struct native_init_report*s,char out[INIT_REPORT_LEN]){
 static const char fmt[]="VORA-INIT4 T=17 P=00 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00";
 _Static_assert(sizeof fmt==INIT_REPORT_LEN,"INIT report size");
 for(size_t i=0;i<sizeof fmt;i++)out[i]=fmt[i];
 const unsigned values[]={s->pci,s->dma,s->stage,s->ran?1+s->result:0,s->timer,s->chunks,s->transfer,s->observations};
 for(unsigned i=0;i<sizeof values/sizeof values[0];i++){
  out[18+i*5]=(char)('0'+values[i]/10);out[19+i*5]=(char)('0'+values[i]%10);
 }
 static const char hex[]="0123456789ABCDEF";
 out[58]=hex[(s->faults>>4)&15];out[59]=hex[s->faults&15];
 out[63]=hex[(s->pci_faults>>4)&15];out[64]=hex[s->pci_faults&15];
}
