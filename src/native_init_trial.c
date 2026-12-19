#include "native_init_trial.h"
#include "io.h"
#include "pcie_aer_read.h"
#include "iwl8265_route.h"
#include "iwl8265_fw_profile.h"
#include "iwl8265_probe.h"
#ifdef VORAMNIA_8265_COMMAND_LAB
#include "iwl8265_native_cmd_policy.h"
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
#include "update_manifest.h"
#endif

#include "uefi_8265_firmware.h"
enum { P_MEM=2, P_BME=4, P_INTX_OFF=0x400 };
struct trial {
 const struct iwl_native_seed*seed;
 const struct vm*vm;
 struct iwl8265_native_dma dma;
 struct native_wifi_timer timer;
 struct wifi_deadline window,total;
#ifdef VORAMNIA_8265_COMMAND_LAB
 struct wifi_deadline command_total;
 uint64_t command_epoch;
 unsigned command_clock;
#endif
 unsigned wait_step,health_skip;
 struct iwl8265_link link;
 struct iwl8265_link_io link_io;
 struct iwl8265_fh fh;
 struct iwl8265_fh_io fh_io;
 struct iwl8265_route route;
 struct iwl8265_fw_profile profile;
 struct iwl8265_route_io route_io;
 const struct pci_inventory*inventory;
 struct iwl_native_pci_errors pci_before,pci_ready;
 unsigned pci_before_ok,pci_ready_ok,pci_faults,emergency;
 struct pcie_ecam_view port[2]; /* endpoint, immediate upstream PCIe port */
 struct pcie_aer_capture aer[2];
 unsigned phase_aer[4]; /* endpoint setup/transfer, upstream setup/transfer */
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
 struct trial*t=ctx;
 const struct iwl_native_seed*s=t->seed;
 uint16_t now=0;
 if((from^to)&~(P_MEM|P_BME|P_INTX_OFF)||((to&P_BME)&&
    ((to&(P_MEM|P_INTX_OFF))!=(P_MEM|P_INTX_OFF)||!t->dma.live||
     t->link.stage!=IWL_LINK_MASTER||!iwl8265_route_ready(&t->route)))||!command(ctx,&now)||from!=now)return 0;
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
static int route_command(void*ctx,const struct pcie_target*root,uint16_t from,uint16_t to){
 const struct trial*t=ctx;
 const uint16_t bit=from^to;
 if((bit!=P_BME
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
    &&bit!=P_INTX_OFF
#endif
   )||root!=&t->route.root||root->bus||
    cfg_read(0,root->bus,root->slot,root->function,0)!=root->id||
    cfg_read(0,root->bus,root->slot,root->function,8)!=root->classrev||
    !iwl_native_same_function(t->seed,cfg_read,0))return 0;
 if((to&P_BME)&&(!t->dma.live||t->link.armed||t->link.held||
    t->link.stage!=IWL_LINK_ROUTE))return 0;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 const int enabling=(to&bit)!=0;
 if(bit==P_INTX_OFF||(bit==P_BME&&enabling&&t->route.irq_required)){
  if(!t->route.fixed_slot||!t->route.irq_attempted||
     (bit==P_INTX_OFF&&((from|to)&P_BME))||
     (enabling&&(!t->dma.live||t->link.armed||t->link.held||t->link.stage!=IWL_LINK_ROUTE)))
   return 0;
  const struct iwl_native_seed*e=t->seed;
  const uint32_t ep=cfg_read(0,e->bus,e->slot,e->function,4);
  if(ep==UINT32_MAX||(ep&(P_BME|(1u<<19)))||
     (enabling&&(uint16_t)ep!=t->link.pio))return 0;
 }
#endif
 const uint32_t saved=inl(0xcf8);
 outl(0xcf8,config_addr(root->bus,root->slot,root->function,4));
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 const uint32_t live=inl(0xcfc);
 const int same=(uint16_t)live==from&&
  ((bit!=P_INTX_OFF&&!(bit==P_BME&&enabling&&t->route.irq_required))||!(live&(1u<<19)));
#else
 const int same=inw(0xcfc)==from;
#endif
 if(same)outw(0xcfc,to); /* Never acknowledge Status at 0x06. */
 const int ok=same&&inw(0xcfc)==to;
 outl(0xcf8,saved);
 return ok;
}
static int mapped_bar(const struct trial*t,uint32_t reg,uint64_t*a){
 if((reg&3u)||reg>8192-sizeof(uint32_t))return 0;
 uint64_t pa=0,flags=0;
 *a=t->seed->base+reg;
 return vm_lookup(t->vm,*a,&pa,&flags)&&pa==*a&&(flags&(VM_UC|VM_W))==(VM_UC|VM_W);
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
 return mapped_bar(t,reg,a);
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
static int rx_interrupt_clock(void*ctx){
 const struct trial*t=ctx;
 uint16_t word=0;
 uint64_t pa=0,flags=0,at=t->seed->base+4;
 if(t->link.stage!=IWL_LINK_RX||!t->link.armed||!t->link.held||
    !command(ctx,&word)||word!=t->link.dma||!vm_lookup(t->vm,at,&pa,&flags)||
    pa!=at||(flags&(VM_UC|VM_W))!=(VM_UC|VM_W))return 0;
 /* Reference legacy RX timer is byte-wide. Do not write the periodic
    interrupt byte next to it, or deliver any PCI interrupt. */
 volatile uint8_t*p=(volatile uint8_t*)(uintptr_t)at;
 *p=0x40;
 return *p==0x40;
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
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
static int join_nonce(void*ctx,uint8_t out[32]){
 struct trial*t=ctx;
 uint32_t lo=0,hi=0;
 __asm__ volatile("lfence; rdtsc; lfence":"=a"(lo),"=d"(hi)::"memory");
 uint8_t seed[24]={0};
 seed[0]=(uint8_t)lo;seed[1]=(uint8_t)(lo>>8);seed[2]=(uint8_t)(lo>>16);seed[3]=(uint8_t)(lo>>24);
 seed[4]=(uint8_t)hi;seed[5]=(uint8_t)(hi>>8);seed[6]=(uint8_t)(hi>>16);seed[7]=(uint8_t)(hi>>24);
 seed[8]=t->seed->bus;seed[9]=t->seed->slot;seed[10]=t->seed->function;
 seed[11]=(uint8_t)t->command_epoch;seed[12]=(uint8_t)(t->command_epoch>>8);
 update_sha256(seed,sizeof seed,out);
 return 1;
}
#endif
static int capture_aer(struct trial*t,unsigned p,struct pcie_aer_status*out){
 const struct pcie_ecam_view *w=t->port+p;
 const struct pcie_target *d=&w->device;
 /* Revalidate the exact function by both paths. Never sample a replacement. */
 return w->page&&cfg_read(0,d->bus,d->slot,d->function,0)==d->id&&
        cfg_read(0,d->bus,d->slot,d->function,8)==d->classrev&&
        pcie_ecam_identity(w)&&pcie_aer_read(pcie_ecam_read32,(void*)w,out);
}
static unsigned report_aer(struct pcie_aer_delta d){return d.valid?(0x80u|d.classes):0;}
static void startup_aer(struct trial*t,unsigned stage){
 for(unsigned p=0;p<2;p++){
  struct pcie_aer_capture *a=t->aer+p;
  if(capture_aer(t,p,a->phase+stage))a->present|=1u<<stage;
  if(stage==PCIE_BEFORE_TRANSFER)t->phase_aer[p*2]=report_aer(pcie_aer_interval(a,PCIE_DMA_SETUP_INTERVAL));
 }
}
static void init_aer(struct trial*t,const struct boot_info*b,const struct pci_inventory*list,struct vm*v){
 uint64_t cr0=0;
 __asm__ volatile("mov %%cr0,%0":"=r"(cr0));
 if(!(cr0&(1ULL<<16)))return; /* Require supervisor protection on our RO mappings. */
 struct pcie_target dev[2]={{IWL8265_PCI_ID,t->seed->class_revision,t->seed->bus,t->seed->slot,t->seed->function},{0}};
 (void)pcie_upstream(list,t->seed->bus,cfg_read,0,dev+1);
 for(unsigned p=0;p<2;p++){
  if(!dev[p].id||!pcie_ecam_map(t->port+p,v,&b->acpi.wlan_mcfg,dev+p,
            b->memory_map,b->map_size,b->descriptor_size))continue;
  __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)t->port[p].page):"memory");
  if(!pcie_ecam_identity(t->port+p))t->port[p].page=0;
 }
}
static void emergency_contain(struct trial*t){
 /* No MAC lease, BAR operations or pointer writes until power-off.
    A BME readback is not proof that previously issued DMA completed. */
 if(!t->emergency)t->emergency=iwl8265_link_emergency(&t->link)?1u:2u;
}
static int gate_setup(struct trial*t){
 t->pci_ready_ok=iwl_native_pci_snapshot(t->seed,cfg_read,0,&t->pci_ready);
 const unsigned setup=(t->pci_before_ok&&t->pci_ready_ok)?
      iwl_native_pci_delta(&t->pci_before,&t->pci_ready):0;
 int extended_ok=1;
 for(unsigned p=0;p<2;p++){
  const struct pcie_aer_capture*a=t->aer+p;
  if(!(a->present&(1u<<PCIE_BEFORE_DMA)))continue;
  const struct pcie_aer_status*before=a->phase+PCIE_BEFORE_DMA;
  struct pcie_aer_status after={0};
  const struct pcie_aer_status*live=capture_aer(t,p,&after)?&after:0;
  t->phase_aer[p*2]=report_aer(pcie_aer_difference(before,live));
  if(!pcie_aer_setup_ok(before,live))extended_ok=0;
 }
 t->phase_aer[0]=pcie_aer_fallback(t->phase_aer[0],setup);
 if(!setup||!pcie_prep_can_submit(setup)||!extended_ok||
    (t->link.armed&&!iwl8265_route_ready(&t->route))){
  emergency_contain(t);
  return 0;
 }
 return 1;
}
/* Poll the path while uploads/ALIVE can still be pending. Never permit
 * a longer time budget to extend use after a fresh severe PCIe fault. */
static int active_path_ok(struct trial*t){
 if(t->emergency)return 0;
 struct iwl_native_pci_errors after;
 const unsigned paired=iwl_native_pci_snapshot(t->seed,cfg_read,0,&after)?
  iwl_native_pci_delta(&t->pci_before,&after):0;
 unsigned detail[2]={0,0};
 int safe=iwl8265_route_ready(&t->route)&&paired&&pcie_prep_can_submit(paired);
 for(unsigned i=0;i<2;i++){
  const struct pcie_aer_capture*a=t->aer+i;
  if(!(a->present&(1u<<PCIE_BEFORE_DMA)))continue;
  const struct pcie_aer_status*before=a->phase+PCIE_BEFORE_DMA;
  struct pcie_aer_status next;
  const struct pcie_aer_status*live=capture_aer(t,i,&next)?&next:0;
  detail[i]=report_aer(pcie_aer_difference(before,live));
  if(!pcie_aer_setup_ok(before,live))safe=0;
 }
 if(!safe){
  t->phase_aer[1]=pcie_aer_fallback(detail[0],paired);
  t->phase_aer[3]=detail[1];
  if(t->link.stage==IWL_LINK_UPLOAD)t->pci_faults=paired;
  emergency_contain(t);
 }
 return safe;
}
static int wait_begin(void*ctx,unsigned us){
 struct trial*t=ctx;
 if(t->emergency)return 0;
#ifdef VORAMNIA_8265_COMMAND_LAB
 if(us==IWL_INIT_REPLY_US
#ifdef VORAMNIA_8265_CAL_LAB
    ||(us==IWL_INIT_CAL_US&&t->command_clock)
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
    ||(us==IWL_RT_SURVEY_US&&t->command_clock&&t->command_epoch==2)
#endif
   ){
  if(!t->command_clock){
   if(t->link.stage!=IWL_LINK_WAIT_REPLY||
      native_wifi_deadline_poll(&t->timer,&t->total)!=1||
      !native_wifi_deadline_begin(&t->timer,&t->command_total,
          IWL_INIT_COMMAND_POLLS*IWL_FW_ALIVE_STEP))return 0;
   t->command_clock=1;
  }
  if(native_wifi_deadline_poll(&t->timer,&t->command_total)!=1)return 0;
  t->wait_step=1;t->health_skip=0;
  return native_wifi_deadline_begin(&t->timer,&t->window,us);
 }
 if(t->command_clock)return 0; /* Never return to uploader callbacks. */
#endif
 if(us!=IWL_FW_CHUNK_US&&us!=IWL_FW_ALIVE_US)return 0;
 if(!t->total.valid&&!native_wifi_deadline_begin(&t->timer,&t->total,IWL_FW_TOTAL_US))return 0;
 if(native_wifi_deadline_poll(&t->timer,&t->total)!=1)return 0; /* No next doorbell after the global limit. */
 t->wait_step=us==IWL_FW_CHUNK_US?1000/IWL_FW_CHUNK_STEP:1;
 t->health_skip=0;
 return native_wifi_deadline_begin(&t->timer,&t->window,us);
}
static enum iwl_wait_state wait_poll(void*ctx,int force){
 struct trial*t=ctx;
 if(t->emergency)return IWL_WAIT_FAULT;
 if(force||!t->health_skip){
  if(!active_path_ok(t))return IWL_WAIT_FAULT;
  t->health_skip=t->wait_step-1;
 }else t->health_skip--;
 struct wifi_deadline *overall_clock=&t->total;
#ifdef VORAMNIA_8265_COMMAND_LAB
 if(t->command_clock)overall_clock=&t->command_total;
#endif
 const int overall=native_wifi_deadline_poll(&t->timer,overall_clock);
 const int window=native_wifi_deadline_poll(&t->timer,&t->window);
 if(overall<0||window<0)return IWL_WAIT_CLOCK;
 return overall&&window?IWL_WAIT_READY:IWL_WAIT_TIMEOUT;
}
static int start(void*ctx,const struct iwl8265_rx_layout*rx){
 struct trial*t=ctx;
 if(!t->dma.live||!t->dma.base||
    ((uint64_t)rx->descriptor_reg<<8)!=t->dma.base||
    !iwl8265_link_prepare(&t->link,&t->link_io,t->profile.phy_sku))return 0;
 __asm__ volatile("mfence":::"memory"); /* Publish the pre-zeroed Keep Warm page before BME. */
 t->pci_before_ok=iwl_native_pci_snapshot(t->seed,cfg_read,0,&t->pci_before);
 if(!t->pci_before_ok||(t->pci_before.pcie&6u))return 0;
 startup_aer(t,PCIE_BEFORE_DMA);
 /* All RX pointers are written and checked while bus mastering is off. */
 t->link.stage=IWL_LINK_RX_POINTERS;
#ifdef VORAMNIA_8265_COMMAND_LAB
 t->fh.staging_bus=t->dma.base+IWL_NATIVE_COMMAND_STAGE;
 const uint64_t warm=t->dma.base+IWL_NATIVE_COMMAND_WARM;
#else
 t->fh.staging_bus=t->dma.base+IWL_RX_BYTES;
 const uint64_t warm=t->dma.base+IWL_NATIVE_WARM_OFFSET;
#endif
 const int primed=iwl8265_fh_prime_receive(&t->fh,rx);
 if(!gate_setup(t)||!primed)return 0;
 t->link.stage=IWL_LINK_ROUTE;
 if(!dma_allowed(t))return 0; /* Recheck live policy before changing a bridge. */
 const struct pcie_target endpoint={IWL8265_PCI_ID,t->seed->class_revision,
                                   t->seed->bus,t->seed->slot,t->seed->function};
 const int route_open=iwl8265_route_open(&t->route,&t->route_io,t->inventory,&endpoint);
 if(!gate_setup(t)||!route_open)return 0;
 const int armed=iwl8265_link_arm(&t->link,warm);
 if(t->link.attempted&&!gate_setup(t))return 0;
 if(!armed)return 0;

 t->link.stage=IWL_LINK_RX;
 const int rx_ready=iwl8265_fh_activate_receive(&t->fh,rx,rx_interrupt_clock);
 if(!gate_setup(t)||!rx_ready)return 0;

 t->link.stage=IWL_LINK_RELEASE_CPU;
 const int cpu_ready=iwl8265_fh_release_cpu(&t->fh);
 if(!gate_setup(t)||!cpu_ready)return 0;

 startup_aer(t,PCIE_BEFORE_TRANSFER);
 return gate_setup(t);
}
static int transfer(void*ctx,const struct iwl8265_chunk*c,const struct iwl8265_fh_write*w,uint32_t*a){
 struct trial*t=ctx;
 t->link.stage=IWL_LINK_UPLOAD;
 if(!active_path_ok(t))return 0;
 /* First chunk uses the existing after-RX snapshot. More chunks get
    their own baseline so a later failure is not misattributed. */
 struct pcie_aer_status before[2];
 unsigned known=0;
 for(unsigned p=0;p<2;p++){
  if(c->ticket==1){
   if(t->aer[p].present&(1u<<PCIE_BEFORE_TRANSFER)){
    before[p]=t->aer[p].phase[PCIE_BEFORE_TRANSFER];known|=1u<<p;
   }
  }else if(capture_aer(t,p,before+p))known|=1u<<p;
 }
 struct iwl_native_pci_errors pci_before;
 int pci_ok=0;
 if(c->ticket==1){
  pci_ok=t->pci_ready_ok;
  if(pci_ok)pci_before=t->pci_ready;
 }else pci_ok=iwl_native_pci_snapshot(t->seed,cfg_read,0,&pci_before);
 const int ok=iwl8265_fh_transfer(&t->fh,c,w,a);
 if(t->emergency)return 0;
 if(!ok&&(t->fh.faults&(1u|4u|8u))){
  emergency_contain(t);
  t->phase_aer[1]=t->phase_aer[3]=0; /* Do not show an older successful sample. */
  return 0;
 }
 if(!ok||c->ticket==1){
  for(unsigned p=0;p<2;p++){
   struct pcie_aer_status after;
   if((known&(1u<<p))&&capture_aer(t,p,&after))
    t->phase_aer[p*2+1]=report_aer(pcie_aer_difference(before+p,&after));
   else t->phase_aer[p*2+1]=0;
  }
  struct iwl_native_pci_errors after;
  if(iwl_native_pci_snapshot(t->seed,cfg_read,0,&after)){
   if(pci_ok)t->phase_aer[1]=pcie_aer_fallback(t->phase_aer[1],
                                         iwl_native_pci_delta(&pci_before,&after));
   if(!ok&&t->pci_before_ok)t->pci_faults=iwl_native_pci_delta(&t->pci_before,&after);
  }
 }
 return ok;
}
static int section(void*ctx,unsigned cpu,unsigned n){
 struct trial*t=ctx;return iwl8265_fh_section(&t->fh,cpu,n);
}
static int cpu_done(void*ctx,unsigned cpu){
 struct trial*t=ctx;
 if(!active_path_ok(t)||!iwl8265_fh_cpu_done(&t->fh,cpu))return 0;
 if(cpu==2)t->link.stage=IWL_LINK_WAIT_REPLY;
 return 1;
}
static int sync_rx(void*ctx,unsigned us){
 struct trial*t=ctx;
 t->link.stage=IWL_LINK_WAIT_REPLY;
 if(!iwl8265_route_ready(&t->route)){emergency_contain(t);return 0;}
 uint16_t cmd=0;
 uint32_t csr=0,fh=0;
 if(!delay(t,us))return 0;
 if(!command(t,&cmd)||cmd!=t->link.dma||!read_mmio(t,8,&csr)||!read_mmio(t,16,&fh)){
  emergency_contain(t);return 0;
 }
 if((csr&((1u<<29)|(1u<<6)))||(fh&(1u<<31))){
  emergency_contain(t);return 0;
 }
 if(csr&(1u<<25))return 0; /* Firmware error; ordinary stop still required. */
 __asm__ volatile("mfence":::"memory");
 return 1;
}
static int stop_endpoint(void*ctx){
 struct trial*t=ctx;
 if(t->emergency)return 0; /* Never release quarantined DMA pages here. */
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

static int stop(void*ctx){
 struct trial*t=ctx;
 const int endpoint_quiet=stop_endpoint(t);
 /* Only restore a bit our trial wrote, after the endpoint stop attempt.
    This also isolates the link on uncertain stop without freeing RAM. */
 const int route_restored=iwl8265_route_close(&t->route,endpoint_quiet);
 return endpoint_quiet&&route_restored;
}

#ifdef VORAMNIA_8265_COMMAND_LAB
/* One exact adapter and ownership generation for the lifetime of this
 * diagnostic boot. No command register call is part of normal startup. */
static struct iwl8265_init_session init_session;
#ifdef VORAMNIA_8265_RUNTIME_LAB
static struct iwl8265_runtime_session runtime_session;
#endif
static int cmd_guard(void*ctx,uint64_t epoch){
 struct trial*t=ctx;
 uint16_t live=0;
 uint32_t iface=0,gp=0;
 if(epoch!=t->command_epoch||t->emergency||t->link.stage!=IWL_LINK_WAIT_REPLY||
    !t->link.armed||t->link.stopped||!t->link.settled||
    !active_path_ok(t)||!dma_allowed(t)||!command(t,&live)||live!=t->link.dma||
    !read_mmio(t,0,&iface)||(iface&((1u<<22)|(1u<<25)|(1u<<27)|(1u<<30)))!=(1u<<22)||
    !read_mmio(t,0x24,&gp)||!(gp&(1u<<27)))return 0;
 /* Where the scheduler bus claims the lease is held, require its exact
    MAC access, ready clock, and awake bit before touching FH/HBUS. */
 return t->link.held?(gp&25u)==9u:!(gp&8u);
}
static int cmd_hold(void*ctx,uint64_t ep){return cmd_guard(ctx,ep)&&enter(ctx)&&cmd_guard(ctx,ep);}
static int cmd_leave(void*ctx){
 const struct trial*t=ctx;
 return cmd_guard(ctx,t->command_epoch)&&leave(ctx);
}
static int cmd_read32(void*ctx,uint32_t reg,uint32_t*out){
 struct trial*t=ctx;uint64_t at=0;
 if(!out||!iwl_native_cmd_read_reg(reg)||!t->link.held||
    !cmd_guard(t,t->command_epoch)||!mapped_bar(t,reg,&at))return 0;
 *out=*(volatile const uint32_t*)(uintptr_t)at;
 return *out!=UINT32_MAX;
}
static int cmd_write32(void*ctx,uint32_t reg,uint32_t v){
 struct trial*t=ctx;uint64_t at=0;
 if(!iwl_native_cmd_write_reg(t->dma.base,reg,v)||!t->link.held||
    !cmd_guard(t,t->command_epoch)||!mapped_bar(t,reg,&at))return 0;
 *(volatile uint32_t*)(uintptr_t)at=v;
 return 1;
}
static int cmd_sync(void*ctx,enum iwl_cmd_sync dir){
 const struct trial*t=ctx;
 if((dir!=IWL_CMD_TO_DEVICE&&dir!=IWL_CMD_FROM_DEVICE)||
    (!!t->link.held!=(dir==IWL_CMD_TO_DEVICE))||!cmd_guard(ctx,t->command_epoch))return 0;
 __asm__ volatile("mfence":::"memory");
 return 1;
}
static int cmd_contain(void*ctx,uint64_t ep){
 struct trial*t=ctx;
 if(ep!=t->command_epoch)return 0;
 emergency_contain(t);
 /* Only an exact PCI config restore here; no BAR operations or free. */
 const int restored=iwl8265_route_close(&t->route,0);
 return t->emergency==1&&restored;
}
enum iwl8265_boot_result native_init_command_result(enum iwl_init_session_result r){
 switch(r){
 case IWL_INIT_REJECTED:return IWL_BOOT_REJECTED;
 case IWL_INIT_DMA_UNAVAILABLE:return IWL_BOOT_NO_DMA;
 case IWL_INIT_START_FAILED:return IWL_BOOT_START_FAILED;
 case IWL_INIT_UPLOAD_FAILED:return IWL_BOOT_TRANSFER_FAILED;
 case IWL_INIT_NO_ALIVE:return IWL_BOOT_ALIVE_TIMEOUT;
 case IWL_INIT_INVALID_ALIVE:return IWL_BOOT_BAD_RX;
 case IWL_INIT_RADIO_BLOCKED:return IWL_BOOT_RX_RADIO_BLOCKED;
 case IWL_INIT_COMMAND_FAILED:return IWL_BOOT_COMMAND_FAILED;
 case IWL_INIT_REPLY_TIMEOUT:return IWL_BOOT_COMMAND_TIMEOUT;
 case IWL_INIT_INVALID_BOARD:return IWL_BOOT_BAD_BOARD;
 case IWL_INIT_BOARD_READY:return IWL_BOOT_BOARD_READY;
 case IWL_INIT_CALIBRATED:return IWL_BOOT_CALIBRATED;
 case IWL_INIT_CAL_FAILED:return IWL_BOOT_CAL_FAILED;
 case IWL_INIT_CAL_TIMEOUT:return IWL_BOOT_CAL_TIMEOUT;
 default:return IWL_BOOT_QUARANTINED;
 }
}
#endif

#ifdef VORAMNIA_8265_RUNTIME_LAB
enum iwl8265_boot_result native_init_runtime_result(enum iwl_runtime_result r){
 switch(r){
 case IWL_RT_REPLAYED:return IWL_BOOT_RT_REPLAYED;
 case IWL_RT_NO_DMA:return IWL_BOOT_NO_DMA;
 case IWL_RT_START:return IWL_BOOT_START_FAILED;
 case IWL_RT_UPLOAD:return IWL_BOOT_TRANSFER_FAILED;
 case IWL_RT_QUARANTINE:return IWL_BOOT_QUARANTINED;
 case IWL_RT_DEADLINE:return IWL_BOOT_RT_TIMEOUT;
 case IWL_RT_SURVEY_READY:return IWL_BOOT_SURVEY_READY;
 case IWL_RT_SURVEY_FAILED:return IWL_BOOT_SURVEY_FAILED;
 case IWL_RT_SURVEY_TIMEOUT:return IWL_BOOT_SURVEY_TIMEOUT;
#ifdef VORAMNIA_8265_JOIN_LAB
 case IWL_RT_JOIN_NO_NETWORK:return IWL_BOOT_JOIN_NO_NETWORK;
 case IWL_RT_JOIN_NOT_WPA2:return IWL_BOOT_JOIN_NOT_WPA2;
 case IWL_RT_JOIN_GAP:return IWL_BOOT_JOIN_GAP;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 case IWL_RT_JOIN_ACTIVE_DONE:return IWL_BOOT_JOIN_ACTIVE_DONE;
 case IWL_RT_JOIN_ACTIVE_FAILED:return IWL_BOOT_JOIN_ACTIVE_FAILED;
 case IWL_RT_JOIN_ACTIVE_TIMEOUT:return IWL_BOOT_JOIN_ACTIVE_TIMEOUT;
 case IWL_RT_JOIN_ACTIVE_REJECTED:return IWL_BOOT_JOIN_ACTIVE_REJECTED;
#endif
#endif
 case IWL_RT_ALIVE:return IWL_BOOT_RT_NO_ALIVE;
 case IWL_RT_SETUP:case IWL_RT_COMMAND:return IWL_BOOT_RT_FAILED;
 default:return IWL_BOOT_REJECTED;
 }
}
#endif
#ifdef VORAMNIA_8265_CONTINUE_LAB
/* Keep transport state in link.stage. Only the public report gets the finer
 * post-ALIVE stage, so no existing callback or DMA guard changes meaning. */
enum iwl8265_link_stage native_init_stage_for_result(enum iwl8265_boot_result r,
                                                     enum iwl8265_link_stage fallback){
 switch(r){
 case IWL_BOOT_BOARD_READY:
 case IWL_BOOT_COMMAND_FAILED:
 case IWL_BOOT_COMMAND_TIMEOUT:
 case IWL_BOOT_BAD_BOARD:return IWL_LINK_COMMAND;
 case IWL_BOOT_CALIBRATED:
 case IWL_BOOT_CAL_FAILED:
 case IWL_BOOT_CAL_TIMEOUT:return IWL_LINK_CALIBRATION;
 case IWL_BOOT_RT_REPLAYED:
 case IWL_BOOT_RT_TIMEOUT:
 case IWL_BOOT_RT_FAILED:return IWL_LINK_RUNTIME;
 case IWL_BOOT_SURVEY_READY:
 case IWL_BOOT_SURVEY_FAILED:
 case IWL_BOOT_SURVEY_TIMEOUT:return IWL_LINK_SURVEY;
#ifdef VORAMNIA_8265_JOIN_LAB
 case IWL_BOOT_CREDENTIALS_CANCELED:
 case IWL_BOOT_CREDENTIALS_UNAVAILABLE:return IWL_LINK_CREDENTIALS;
 case IWL_BOOT_JOIN_NO_NETWORK:
 case IWL_BOOT_JOIN_NOT_WPA2:return IWL_LINK_JOIN_MATCH;
 case IWL_BOOT_JOIN_GAP:return IWL_LINK_JOIN_GAP;
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 case IWL_BOOT_JOIN_ACTIVE_DONE:
 case IWL_BOOT_JOIN_ACTIVE_FAILED:
 case IWL_BOOT_JOIN_ACTIVE_TIMEOUT:
 case IWL_BOOT_JOIN_ACTIVE_REJECTED:return IWL_LINK_JOIN_ACTIVE;
#endif
#endif
 default:return fallback; /* Keep WAIT_REPLY for a missing regular ALIVE. */
 }
}
#endif
static void native_firmware_run(const struct boot_info*b,struct pci_inventory*list,struct vm*v,struct physmem*m,
                     int config_ok,int own_paging,unsigned runtime,
#ifdef VORAMNIA_8265_JOIN_LAB
                     const struct wifi_credentials *join_creds,
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
                     const struct wifi_update_request *update_request,
#endif
                     struct native_init_report*out){
 (void)runtime;
 *out=(struct native_init_report){0};
 out->pci=config_ok?iwl_native_validate(&b->wlan,list,cfg_read,0):IWL_NATIVE_CONFIG_UNAVAILABLE;
 if(out->pci!=IWL_NATIVE_WINDOW_READY)return;
 struct iwl8265_native_platform platform={0};
 struct trial t;
 for(size_t i=0;i<sizeof t;i++)((volatile unsigned char*)&t)[i]=0;
 t.seed=&b->wlan;t.vm=v;t.inventory=list;
#ifdef VORAMNIA_8265_COMMAND_LAB
 t.command_epoch=runtime?2:1;
#endif
 t.fh.firmware_phase=runtime?IWL8265_RUNTIME:IWL8265_INIT;
 t.route_io=(struct iwl8265_route_io){&t,cfg_read,route_command};
 const int prepared=iwl8265_platform_prepare(&platform,&t.dma,b,v,m,list,cfg_read,0,own_paging);
 out->dma=platform.policy;
 if(!prepared){
  if(out->dma==DMAR_IDENTITY)out->pci=IWL_NATIVE_BAD_MAPPING;
  return;
 }
 native_wifi_timer_init(&t.timer,b->acpi.wlan_pm);
 out->timer=t.timer.kind;
 if(!out->timer)return;
 if(!iwl8265_read_profile(b->wlan_firmware,IWL8265_FIRMWARE_BYTES,&t.profile)){
  out->ran=1;out->stage=IWL_LINK_PROFILE;out->result=IWL_BOOT_REJECTED;return;
 }
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 /* Read PCI configuration before resetting the card or reserving DMA buffers.
    The live route is independently re-evaluated at the existing write gate. */
 const struct pcie_target endpoint={IWL8265_PCI_ID,b->wlan.class_revision,
                                    b->wlan.bus,b->wlan.slot,b->wlan.function};
 out->route_detail=iwl8265_route_inspect(&t.route_io,list,&endpoint);
 if(out->route_detail){
  out->ran=1;out->stage=IWL_LINK_ROUTE;out->route=IWL_ROUTE_REFUSED;
  out->result=IWL_BOOT_START_FAILED;
  return;
 }
#endif
 init_aer(&t,b,list,v);
 for(unsigned off=0;off<8192;off+=4096)
  __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)b->wlan.base+off):"memory");
 t.link_io=(struct iwl8265_link_io){
  .rx={.ctx=&t,.bar_bytes=8192,.read=read_mmio,.write=write_mmio,.wait_us=delay,.publish_buffers=publish},
  .command=command,.change=change,.dma_allowed=dma_allowed,.contain=contain
 };
 t.fh_io=(struct iwl8265_fh_io){
  .rx=t.link_io.rx,.nic_enter=enter,.nic_leave=leave,.prph_read=prph_read,.prph_write=prph_write,
  .bus_master_clear=bus_off,.release_link=release,.wait={wait_begin,wait_poll}
 };
 t.fh.io=&t.fh_io;
 const struct iwl8265_boot_ops ops={&t,preflight,start,transfer,section,cpu_done,sync_rx,stop,{wait_begin,wait_poll}};
 out->ran=1;
#ifdef VORAMNIA_8265_COMMAND_LAB
 const struct iwl8265_cmd_bar cb={&t,cmd_guard,cmd_hold,cmd_leave,cmd_read32,cmd_write32,cmd_sync,delay,cmd_contain};
 const struct iwl8265_init_ops init_ops={.boot=&ops,.bar=&cb,.sram_start=IWL_DEVICE_SMEM,
  .sram_end=IWL_DEVICE_DCCM_END,.epoch=t.command_epoch,.sram_allowed=iwl_native_cmd_scheduler
#ifdef VORAMNIA_8265_CAL_LAB
  ,.cal_adapter=(uint64_t)IWL8265_PCI_ID<<32|(uint64_t)t.seed->bus<<16|
                (uint64_t)t.seed->slot<<8|t.seed->function
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
  ,.scan_policy=runtime?IWL_SURVEY_BOOT_POLICY:0
#endif
#ifdef VORAMNIA_8265_JOIN_LAB
  ,.join_credentials=runtime?join_creds:0
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
  ,.join_nonce=join_nonce,.join_nonce_ctx=&t
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  ,.update_request=runtime?update_request:0
#endif
 };

 struct iwl8265_scan_board board;
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(runtime){
  out->result=native_init_runtime_result(iwl8265_native_runtime_once(&t.dma,&runtime_session,&init_session,&init_ops,
                    b->wlan_firmware,IWL8265_FIRMWARE_BYTES));
#ifdef VORAMNIA_8265_SURVEY_LAB
  if(out->result==IWL_BOOT_SURVEY_READY)out->networks=runtime_session.view;
#ifdef VORAMNIA_8265_JOIN_LAB
  if(out->result==IWL_BOOT_JOIN_GAP
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
     ||out->result==IWL_BOOT_JOIN_ACTIVE_DONE||out->result==IWL_BOOT_JOIN_ACTIVE_FAILED||
     out->result==IWL_BOOT_JOIN_ACTIVE_TIMEOUT||out->result==IWL_BOOT_JOIN_ACTIVE_REJECTED
#endif
    ){
   out->join_matched=runtime_session.join_matched;
   out->join_channel=runtime_session.join_channel;
   for(unsigned i=0;i<6;i++)out->join_bssid[i]=runtime_session.join_bssid[i];
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
   out->join_stage=runtime_session.join_stage;
   out->join_error=runtime_session.join_error;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
   out->update_status=runtime_session.update_status;
   out->update_stage=runtime_session.update_stage;
#endif
#endif
  }
#endif
#endif
 }else
#endif
 out->result=native_init_command_result(iwl8265_native_init_once(&t.dma,&init_session,&init_ops,
                    b->wlan_firmware,IWL8265_FIRMWARE_BYTES,&board));
#else
 out->result=iwl8265_native_boot_once(&t.dma,&ops,b->wlan_firmware,IWL8265_FIRMWARE_BYTES);
#endif
#ifdef VORAMNIA_8265_CONTINUE_LAB
 out->stage=native_init_stage_for_result(out->result,t.link.stage);
#else
 out->stage=t.link.stage;
#endif
 out->chunks=t.fh.ticket;out->transfer=t.fh.phase;out->observations=t.fh.observations;
 out->faults=t.fh.faults;out->pci_faults=t.pci_faults;out->emergency=t.emergency;out->route=t.route.result;
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 if(t.link.stage==IWL_LINK_ROUTE&&t.route.result==IWL_ROUTE_REFUSED)
  out->route_detail=t.route.detail;
#endif
 for(unsigned i=0;i<4;i++)out->phase_aer[i]=t.phase_aer[i];
}

void native_init_run(const struct boot_info*b,struct pci_inventory*list,struct vm*v,struct physmem*m,
                    int config_ok,int own_paging,struct native_init_report*out){
 native_firmware_run(b,list,v,m,config_ok,own_paging,0,
#ifdef VORAMNIA_8265_JOIN_LAB
  0,
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  0,
#endif
  out);
#ifdef VORAMNIA_8265_RUNTIME_LAB
 /* A fresh one-boot owner must not touch any device or page if INIT
    could not stop its command engine, DMA, or attributable PCIe route. */
 if(out->result==IWL_BOOT_CALIBRATED&&init_session.runtime_ready)
  native_firmware_run(b,list,v,m,config_ok,own_paging,1,
#ifdef VORAMNIA_8265_JOIN_LAB
   0,
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
   0,
#endif
   out);
#endif
}
#ifdef VORAMNIA_8265_JOIN_LAB
void native_init_join_credentials_failed(struct native_init_report*out,int unavailable){
 if(!out)return;
 *out=(struct native_init_report){0};
 out->stage=IWL_LINK_CREDENTIALS;
 out->result=unavailable?IWL_BOOT_CREDENTIALS_UNAVAILABLE:IWL_BOOT_CREDENTIALS_CANCELED;
}
void native_init_join_run(const struct boot_info*b,struct pci_inventory*list,struct vm*v,struct physmem*m,
                     int config_ok,int own_paging,const struct wifi_credentials*creds,
                     struct native_init_report*out){
 if(!out)return;
 if(!creds||!wifi_credentials_valid(creds)){
  native_init_join_credentials_failed(out,0);return;
 }
 native_firmware_run(b,list,v,m,config_ok,own_paging,0,creds,
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  0,
#endif
  out);
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(out->result==IWL_BOOT_CALIBRATED&&init_session.runtime_ready)
  native_firmware_run(b,list,v,m,config_ok,own_paging,1,creds,
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
   0,
#endif
   out);
#endif
}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
void native_init_join_update_run(const struct boot_info*b,struct pci_inventory*list,struct vm*v,struct physmem*m,
                     int config_ok,int own_paging,const struct wifi_credentials*creds,
                     const struct wifi_update_request*update_request,struct native_init_report*out){
 if(!out)return;
 if(!creds||!wifi_credentials_valid(creds)){
  native_init_join_credentials_failed(out,0);return;
 }
 native_firmware_run(b,list,v,m,config_ok,own_paging,0,creds,update_request,out);
#ifdef VORAMNIA_8265_RUNTIME_LAB
 if(out->result==IWL_BOOT_CALIBRATED&&init_session.runtime_ready)
  native_firmware_run(b,list,v,m,config_ok,own_paging,1,creds,update_request,out);
#endif
}
#endif
#endif
int native_init_quarantined(const struct native_init_report*s){
 return s&&(s->result==IWL_BOOT_QUARANTINED||s->emergency!=0);
}
void native_init_text(const struct native_init_report*s,char out[INIT_REPORT_LEN]){
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 #define TRIAL_REVISION "43"
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
 #define TRIAL_REVISION "42"
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
 #define TRIAL_REVISION "41"
#elif defined(VORAMNIA_8265_JOIN_LAB)
 #define TRIAL_REVISION "40"
#elif defined(VORAMNIA_8265_CONTINUE_LAB)
 #define TRIAL_REVISION "39"
#elif defined(VORAMNIA_8265_BRIDGE_IRQ_LAB)
 #define TRIAL_REVISION "38"
#elif defined(VORAMNIA_8265_FIXED_SLOT_LAB)
 #define TRIAL_REVISION "36"
#elif defined(VORAMNIA_8265_ROUTE_DETAIL_LAB)
 #define TRIAL_REVISION "35"
#elif defined(VORAMNIA_8265_SURVEY_LAB)
 #define TRIAL_REVISION "34"
#elif defined(VORAMNIA_8265_RUNTIME_LAB)
 #define TRIAL_REVISION "33"
#elif defined(VORAMNIA_8265_CAL_LAB)
 #define TRIAL_REVISION "32"
#elif defined(VORAMNIA_8265_COMMAND_LAB)
 #define TRIAL_REVISION "31"
#else
 #define TRIAL_REVISION "25"
#endif
 static const char fmt[]="VORA-INIT6 T=" TRIAL_REVISION " P=00 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000";
 _Static_assert(sizeof fmt==INIT_REPORT_LEN,"INIT report size");
 for(size_t i=0;i<sizeof fmt;i++)out[i]=fmt[i];
 unsigned detail=s->transfer;
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 /* X is a route reason only at that stage, where no transfer has started. */
 if(s->stage==IWL_LINK_ROUTE&&s->route==IWL_ROUTE_REFUSED)detail=s->route_detail;
#endif
 unsigned activity=s->ran?1+s->result:0;
#ifdef VORAMNIA_8265_JOIN_LAB
 if(!s->ran&&s->stage==IWL_LINK_CREDENTIALS)activity=1+s->result;
#endif
 const unsigned values[]={s->pci,s->dma,s->stage,activity,s->timer,s->chunks,detail,s->observations};
 for(unsigned i=0;i<sizeof values/sizeof values[0];i++){
  out[18+i*5]=(char)('0'+values[i]/10);out[19+i*5]=(char)('0'+values[i]%10);
 }
 static const char hex[]="0123456789ABCDEF";
 out[58]=hex[(s->faults>>4)&15];out[59]=hex[s->faults&15];
 out[63]=hex[(s->pci_faults>>4)&15];out[64]=hex[s->pci_faults&15];
 for(unsigned i=0;i<4;i++){
  out[68+2*i]=hex[(s->phase_aer[i]>>4)&15];out[69+2*i]=hex[s->phase_aer[i]&15];
 }
 out[76]=hex[s->emergency&15];out[77]=hex[s->route&15];
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 out[68]=hex[(s->join_stage>>4)&15];out[69]=hex[s->join_stage&15];
 out[70]=hex[(s->join_error>>4)&15];out[71]=hex[s->join_error&15];
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 out[72]=hex[(s->update_status>>4)&15];out[73]=hex[s->update_status&15];
 out[74]=hex[(s->update_stage>>4)&15];out[75]=hex[s->update_stage&15];
#endif
}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
const char*native_init_update_detail(const struct native_init_report*s){
 if(!s)return "NO UPDATE ACTION";
 if(native_init_quarantined(s))return "DMA QUARANTINE - POWER OFF";
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 if(s->update_status==WU_STAGED)return "SIGNED PACKAGE STAGED ON USB";
 if(s->update_status==WU_STORE_ERROR&&s->update_stage)
  return signed_update_status_text((enum signed_update_status)s->update_stage);
#else
 if(s->update_status==WU_STAGED)return "SIGNED PACKAGE STAGED IN RAM";
#endif
 if(s->update_status==WU_VERIFY_REFUSED)
  return signed_update_status_text((enum signed_update_status)s->update_stage);
 if(s->update_status==WU_STORE_ERROR)return "UPDATE STORE FAILED";
 return wifi_update_status_text(s->update_status);
}
const char*native_init_update_note(const struct native_init_report*s){
 const int staged=s&&!native_init_quarantined(s)&&s->update_status==WU_STAGED;
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 return staged?"USB STAGE / ACTIVE UNCHANGED":"NO USB STAGE / ACTIVE UNCHANGED";
#else
 return staged?"RAM STAGE / NO USB WRITE":"NO RAM STAGE / NO USB WRITE";
#endif
}
#endif
