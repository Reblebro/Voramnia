#include "iwl8265_native.h"
#include "iwl8265_native_clock.h"
#include "iwl8265_probe.h"
#include "uefi_pci_io.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned fake;
static handle devices[]={&fake,&fake};
static uint32_t cfg[64];
static uint8_t resource[46],descs[80];
static _Alignas(4096) uint64_t page_tables[32][512];
static struct vm vm;
static struct pci_inventory inventory;
static struct iwl_native_seed seed;
static unsigned entries,segment,wrong_slot,fail_release;
static unsigned cmd_writes,csr_reads,csr_writes,elapsed,clock_asleep,fail_after_write,unexpected_bme,fail_restore;
static uint32_t gp;
static void put(uint8_t*d,unsigned len,uint64_t value){
 for(unsigned n=0;n<len;n++)d[n]=(uint8_t)(value>>(n*8));
}
static uint32_t read_cfg(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint8_t off){
 assert(ctx==&fake&&b==2&&s==3&&!f&&!(off&3));
 return cfg[off/4];
}
static status efi_cfg(struct pci_io*p,unsigned width,uint32_t off,size_t count,void*dst){
 (void)p;assert(!(off&3)&&off<256&&count==1);
 if(width==2){*(uint32_t*)dst=cfg[off/4];return 0;}
 assert(width==1&&off==4);
 *(uint16_t*)dst=(uint16_t)cfg[off/4];return 0;
}
static status efi_location(struct pci_io*p,size_t*seg,size_t*b,size_t*s,size_t*f){
 (void)p;*seg=segment;*b=2;*s=wrong_slot?32:3;*f=0;return 0;
}
static status efi_bar(struct pci_io*p,uint8_t index,uint64_t*support,void**d){
 (void)p;assert(!index&&!support);*d=resource;return 0;
}
static struct pci_io io={.cfg_read=efi_cfg,.location=efi_location,.bar_attributes=efi_bar};
static status release(void*p){assert(p==devices||p==resource);return fail_release;}
static status locate(unsigned search,const struct guid*p,void*k,size_t*n,handle**h){
 assert(search==2&&p->a==0x4cf5b200&&!k);*n=entries;*h=devices;return 0;
}
static status get(handle h,const struct guid*g,void**v,handle a,handle c,uint32_t attr){
 assert(h==&fake&&g->a==0x4cf5b200&&!a&&!c&&attr==2);*v=&io;return 0;
}
static struct boot_services bs={.fn={[6]=release,[32]=get,[36]=locate}};
static struct system_table sys={.boot=&bs};

static void reset(void){
 memset(cfg,0,sizeof cfg);memset(resource,0,sizeof resource);memset(descs,0,sizeof descs);
 entries=1;segment=wrong_slot=fail_release=0;
 cmd_writes=csr_reads=csr_writes=elapsed=clock_asleep=fail_after_write=unexpected_bme=fail_restore=gp=0;
 cfg[0]=IWL8265_PCI_ID;cfg[1]=1u<<20;cfg[2]=(IWL8265_PCI_NETWORK_OTHER<<8)|0x78;
 cfg[4]=0xd0000004;
 cfg[0x34/4]=0x40;
 cfg[0x40/4]=(0x50<<8)|1; /* PM, D0. */
 cfg[0x50/4]=(0x60<<8)|5; /* MSI off. */
 cfg[0x60/4]=0x11;          /* MSI-X off. */
 resource[0]=0x8a;resource[1]=43;
 put(resource+14,8,0xd0000000u);put(resource+38,8,8192);
 inventory.count=inventory.total=1;
 inventory.devices[0]=(struct pci_device){.bus=2,.slot=3,.vendor=0x8086,.device=0x24fd,
                                           .baseclass=2,.subclass=0x80};
 assert(vm_init(&vm,page_tables,32));
 efi_iwl_native_seed(&sys,&seed);
 assert(seed.found&&seed.base==0xd0000000&&seed.length==8192&&seed.bus==2);
}
static enum iwl_native_result observe(void){return iwl_native_validate(&seed,&inventory,read_cfg,&fake);}

static int command(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint16_t val){
 assert(ctx==&fake&&b==2&&s==3&&!f&&!(val&5)&&!(cfg[1]&4));
 assert((val^((uint16_t)cfg[1]))==0x402);
 cmd_writes++;
 if(fail_restore&&cmd_writes==2)return 0;
 cfg[1]=(cfg[1]&0xffff0000u)|val;
 return !fail_after_write||cmd_writes!=1;
}
static int read_csr(void*ctx,uint64_t addr,uint32_t*val){
 assert(ctx==&fake&&(uint16_t)cfg[1]==0x402);
 assert(addr==seed.base+IWL8265_CSR_REV||addr==seed.base+IWL8265_CSR_GP);
 csr_reads++;*val=addr==seed.base+IWL8265_CSR_REV?0x230:gp;return 1;
}
static int write_csr(void*ctx,uint64_t addr,uint32_t val){
 assert(ctx==&fake&&(uint16_t)cfg[1]==0x402&&addr==seed.base+IWL8265_CSR_GP);
 assert((val^gp)==4);
 gp=val;csr_writes++;return 1;
}
static int wait_us(void*ctx,unsigned us){
 assert(ctx==&fake&&(uint16_t)cfg[1]==0x402);
 assert(us==2||us==100);
 elapsed+=us;
 if(unexpected_bme)cfg[1]|=4;
 if(!clock_asleep&&elapsed>=202)gp|=1;
 return 1;
}
static enum iwl8265_clock_result transaction(void){
 static const struct iwl_native_clock_ops ops={read_cfg,command,read_csr,write_csr,wait_us};
 return iwl_native_clock_once(&seed,&inventory,&vm,descs,sizeof descs,40,&ops,&fake);
}
int main(void){
 reset();assert(observe()==IWL_NATIVE_WINDOW_READY);
 struct iwl_native_pci_errors before,after;
 assert(!iwl_native_pci_snapshot(&seed,read_cfg,&fake,&before)); /* PCIe capability omitted. */
 cfg[0x60/4]|=0x70<<8;
 cfg[0x70/4]=0x10;
 cfg[1]|=0x80000000;
 cfg[0x78/4]=1u<<16;
 assert(iwl_native_pci_snapshot(&seed,read_cfg,&fake,&before)&&before.legacy==0x8000&&before.pcie==1);
 assert(iwl_native_pci_delta(&before,&before)==1);
 cfg[1]|=0x20000004u; /* New received master abort; BME is locally owned here. */
 cfg[0x78/4]|=8u<<16;
 assert(iwl_native_pci_snapshot(&seed,read_cfg,&fake,&after)&&
        iwl_native_pci_delta(&before,&after)==0x85);
 assert(cfg[1]==0xa0100004u&&cfg[0x78/4]==0x90000u&&!cmd_writes);
 cfg[0x70/4]|=0x40<<8; /* Cycle. */
 assert(!iwl_native_pci_snapshot(&seed,read_cfg,&fake,&after));
 reset();
 assert(iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40));
 assert(!vm_lookup(&vm,seed.base+4096,0,0));
 assert(!iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40));
 reset();put(descs,4,7);put(descs+8,8,seed.base);put(descs+24,8,1);
 assert(!iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40)); /* RAM overlap. */
 put(descs,4,11);
 assert(iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40));
 reset();put(descs,4,11);put(descs+8,8,seed.base);put(descs+24,8,1);put(descs+32,8,1ULL<<63);
 assert(!iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40)); /* Runtime overlap. */
 reset();assert(vm_map(&vm,seed.base,4096,VM_UC));
 assert(!iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40)); /* Other mapping. */
 reset();assert(iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40));
 uint64_t pa=0,access=0;
 assert(vm_lookup(&vm,seed.base+8191,&pa,&access)&&pa==seed.base+8191&&(access&VM_UC)==VM_UC);
 reset();put(descs,4,7);put(descs+8,8,seed.base+4096);put(descs+24,8,1);
 assert(!iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40)); /* Page two overlaps RAM. */
 assert(!vm_lookup(&vm,seed.base,0,0)); /* Never partially map an unsafe pair. */
 put(descs,4,11);put(descs+32,8,1ULL<<63);
 assert(!iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40)); /* Runtime MMIO. */
 put(descs+32,8,0);assert(iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40));
 reset();assert(vm_map(&vm,seed.base+4096,4096,VM_UC));
 assert(!iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40)); /* Existing page two. */
 assert(!vm_lookup(&vm,seed.base,0,0));
 reset();seed.length=4096;
 assert(!iwl_native_map_flow_pages(&seed,&vm,descs,sizeof descs,40));
 assert(iwl_native_map_clock_page(&seed,&vm,descs,sizeof descs,40));
 reset();inventory.count=inventory.total=0;assert(observe()==IWL_NATIVE_MISSING);
 reset();inventory.total=257;assert(observe()==IWL_NATIVE_AMBIGUOUS);
 reset();inventory.devices[1]=inventory.devices[0];inventory.count=inventory.total=2;
 assert(observe()==IWL_NATIVE_AMBIGUOUS);
 reset();cfg[2]^=1;assert(observe()==IWL_NATIVE_ID_CHANGED);
 reset();cfg[3]=1u<<16;assert(observe()==IWL_NATIVE_ID_CHANGED);
 reset();cfg[4]^=0x1000;assert(observe()==IWL_NATIVE_BAR_CHANGED);
 reset();cfg[5]=1;assert(observe()==IWL_NATIVE_BAR_CHANGED);
 reset();cfg[1]|=4;assert(observe()==IWL_NATIVE_ACTIVE);
 reset();seed.command=1;assert(observe()==IWL_NATIVE_ACTIVE);
 reset();cfg[0x44/4]=3;assert(observe()==IWL_NATIVE_POWERED_DOWN);
 reset();cfg[0x50/4]|=1u<<16;assert(observe()==IWL_NATIVE_ACTIVE);
 reset();cfg[0x60/4]|=1u<<31;assert(observe()==IWL_NATIVE_ACTIVE);
 reset();cfg[0x60/4]|=0x40<<8;assert(observe()==IWL_NATIVE_CAPS_UNKNOWN);
 reset();cfg[0x34/4]=0xff;assert(observe()==IWL_NATIVE_CAPS_UNKNOWN);
 reset();cfg[0x44/4]=UINT32_MAX;assert(observe()==IWL_NATIVE_CAPS_UNKNOWN);
 reset();cfg[0x40/4]&=~255u;assert(observe()==IWL_NATIVE_CAPS_UNKNOWN);
 reset();entries=2;efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();segment=1;efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();wrong_slot=1;efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();fail_release=1;efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();resource[30]=1;efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();put(resource+38,8,4097);efi_iwl_native_seed(&sys,&seed);assert(observe()==IWL_NATIVE_NO_SEED);
 reset();assert(!iwl_native_bar(&seed,resource,45));assert(!seed.base);
 puts("PASS: native 8265 exact PCI identity, quiet D0, unaliased UC control page, and safe refusal");
 reset();assert(transaction()==IWL_CLOCK_READY);
 assert(cmd_writes==2&&csr_writes==2&&elapsed==202&&(uint16_t)cfg[1]==0&&gp==1);
 reset();clock_asleep=1;assert(transaction()==IWL_CLOCK_TIMEOUT);
 assert(elapsed==25002&&cmd_writes==2&&csr_writes==2&&(uint16_t)cfg[1]==0&&!gp);
 reset();cfg[1]|=4;assert(transaction()==IWL_CLOCK_CLAIM_FAILED);
 assert(!cmd_writes&&!csr_reads&&!csr_writes);
 reset();assert(vm_map(&vm,seed.base,4096,VM_UC));assert(transaction()==IWL_CLOCK_NO_BAR);
 assert(!cmd_writes&&!csr_reads&&!csr_writes);
 reset();fail_after_write=1;assert(transaction()==IWL_CLOCK_NO_MMIO);
 assert(cmd_writes==2&&!csr_reads&&!csr_writes&&(uint16_t)cfg[1]==0);
 reset();fail_restore=1;assert(transaction()==IWL_CLOCK_CLEANUP);
 assert(cmd_writes==2&&(uint16_t)cfg[1]==0x402);
 reset();unexpected_bme=1;assert(transaction()==IWL_CLOCK_CLEANUP);
 assert(cmd_writes==1&&csr_writes==1&&(uint16_t)cfg[1]==0x406); /* Never clear the surprise. */
 puts("PASS: simulated native non-DMA clock startup, bounded timeout, and command/CSR restoration");
}
