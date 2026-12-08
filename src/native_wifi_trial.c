#include "native_wifi_trial.h"
#include "io.h"

struct clock_backend {
 const struct iwl_native_seed*s;
 struct wifi_pm pm;
 uint64_t hz,mask;
 enum wifi_time_kind kind;
 unsigned page_live;
};

static uint32_t config_select(uint8_t b,uint8_t s,uint8_t f,uint8_t reg){
 return 0x80000000u|((uint32_t)b<<16)|((uint32_t)s<<11)|((uint32_t)f<<8)|(reg&0xfcu);
}
static uint32_t cfg_read(void*unused,uint8_t b,uint8_t s,uint8_t f,uint8_t reg){
 (void)unused;
 uint32_t prev=inl(0xcf8);
 outl(0xcf8,config_select(b,s,f,reg));
 uint32_t value=inl(0xcfc);
 outl(0xcf8,prev);
 return value;
}
static int cfg_command(void*context,uint8_t b,uint8_t d,uint8_t f,uint16_t val){
 struct clock_backend*c=context;
 if(b!=c->s->bus||d!=c->s->slot||f!=c->s->function||(val&5)||
    cfg_read(c,b,d,f,0)!=IWL8265_PCI_ID||cfg_read(c,b,d,f,8)!=c->s->class_revision)return 0;
 const uint32_t prev=inl(0xcf8);
 outl(0xcf8,config_select(b,d,f,4));
 const uint16_t live=inw(0xcfc);
 const int allowed=live!=UINT16_MAX&&!(live&5)&&!((live^val)&~0x402u);
 if(allowed)outw(0xcfc,val); /* 16-bit Command only; preserve adjacent W1C Status. */
 const int verified=allowed&&inw(0xcfc)==val;
 outl(0xcf8,prev);
 return verified;
}
static int csr_read(void*context,uint64_t addr,uint32_t*value){
 struct clock_backend*c=context;
 if(addr!=c->s->base+IWL8265_CSR_REV&&addr!=c->s->base+IWL8265_CSR_GP)return 0;
 if(!c->page_live){
  __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)c->s->base):"memory");
  c->page_live=1;
 }
 *value=*(volatile uint32_t*)(uintptr_t)addr;
 return *value!=UINT32_MAX;
}
static int csr_write(void*context,uint64_t addr,uint32_t v){
 struct clock_backend*c=context;
 if(addr!=c->s->base+IWL8265_CSR_GP||!c->page_live)return 0;
 volatile uint32_t*p=(volatile uint32_t*)(uintptr_t)addr;
 const uint32_t live=*p;
 if(live==UINT32_MAX||(live&8))return 0; /* No access request can be active. */
 if((live^v)&4)*p=(live&~4u)|(v&4u);  /* Own INIT_DONE only. */
 const uint32_t after=*p;               /* Flush posted write and verify. */
 return after!=UINT32_MAX&&!((after^v)&4);
}
static void cpuid(uint32_t leaf,uint32_t*r){
 __asm__ volatile("cpuid":"=a"(r[0]),"=b"(r[1]),"=c"(r[2]),"=d"(r[3]):"a"(leaf),"c"(0));
}
static uint64_t exact_tsc_hz(void){
 uint32_t r[4];
 cpuid(0,r);
 if(r[0]<0x15||r[1]!=0x756e6547||r[3]!=0x49656e69||r[2]!=0x6c65746e)return 0;
 cpuid(1,r);if(!(r[3]&(1u<<4))||!(r[3]&(1u<<26)))return 0; /* RDTSC and LFENCE. */
 cpuid(0x80000000u,r);if(r[0]<0x80000007u)return 0;
 cpuid(0x80000007u,r);if(!(r[3]&(1u<<8)))return 0;
 cpuid(0x15,r);
 if(!r[0]||!r[1]||!r[2])return 0; /* No assumed frequency from model or boost. */
 uint64_t hz=((uint64_t)r[2]*r[1]+r[0]-1)/r[0];
 return hz>=100000000&&hz<=10000000000ull?hz:0;
}
static int tick(void*ctx,uint64_t*out){
 const struct clock_backend*c=ctx;
 __asm__ volatile("pause":::"memory");
 if(c->kind==WIFI_TIME_PM){
  const uint32_t raw=inl(c->pm.port);
  if(raw==UINT32_MAX)return 0;
  *out=raw&c->pm.mask;return 1;
 }
 if(c->kind==WIFI_TIME_TSC){
  uint32_t lo,hi;
  __asm__ volatile("lfence; rdtsc; lfence":"=a"(lo),"=d"(hi)::"memory");
  *out=((uint64_t)hi<<32)|lo;return 1;
 }
 return 0;
}
static int pause_us(void*context,unsigned us){
 struct clock_backend*c=context;
 return wifi_wait_ticks(tick,c,c->mask,wifi_ticks_for_us(c->hz,us),100000);
}
static void init_timer(struct clock_backend*c){
 uint64_t hz=exact_tsc_hz();
 if(hz){
  c->kind=WIFI_TIME_TSC;c->hz=hz;c->mask=UINT64_MAX;
  if(pause_us(c,2))return;
 }
 if(c->pm.port){
  c->kind=WIFI_TIME_PM;c->hz=3579545;c->mask=c->pm.mask;
  if(pause_us(c,2))return;
 }
 c->kind=WIFI_TIME_NONE;
}

void native_wifi_run(const struct boot_info*b,const struct pci_inventory*list,struct vm*v,
                     int config_ok,int own_paging,struct native_wifi_status*out){
 static const struct iwl_native_clock_ops ops={cfg_read,cfg_command,csr_read,csr_write,pause_us};
 *out=(struct native_wifi_status){0};
 if(!config_ok){out->guard=IWL_NATIVE_CONFIG_UNAVAILABLE;return;}
 out->guard=iwl_native_validate(&b->wlan,list,cfg_read,0);
 if(out->guard!=IWL_NATIVE_WINDOW_READY)return;
 if(!own_paging){out->guard=IWL_NATIVE_BAD_MAPPING;return;}
 struct clock_backend link={.s=&b->wlan,.pm=b->acpi.wlan_pm};
 init_timer(&link);
 out->timer=link.kind;
 if(!link.kind){out->clock=IWL_CLOCK_UNAVAILABLE;return;}
 out->clock=iwl_native_clock_once(&b->wlan,list,v,b->memory_map,b->map_size,b->descriptor_size,&ops,&link);
 if(out->clock==IWL_CLOCK_NO_BAR)out->guard=IWL_NATIVE_BAD_MAPPING;
}

void native_wifi_text(const struct native_wifi_status*s,char out[31]){
 static const char format[]="VORA-WIFI3 T=12 P=00 R=00 D=00";
 _Static_assert(sizeof format==31,"QR trace size");
 for(size_t i=0;i<sizeof format;i++)out[i]=format[i];
 out[18]=(char)('0'+s->guard/10);out[19]=(char)('0'+s->guard%10);
 out[23]=(char)('0'+s->clock/10);out[24]=(char)('0'+s->clock%10);
 out[29]=(char)('0'+s->timer);
}
