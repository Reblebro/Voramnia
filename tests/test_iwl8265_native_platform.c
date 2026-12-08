#include "iwl8265_native_platform.h"
#include "iwl8265_probe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(4096) uint64_t tables[32][512];
static struct vm vm;
static struct boot_info b;
static struct physmem mem;
static struct iwl8265_native_platform platform;
static struct iwl8265_native_dma dma;
static enum dmar_identity dmar_state;
static unsigned probes,reg_reads;
static struct pci_inventory inv;
static uint32_t cfg[64];
static uint8_t map[80];

static void put(uint8_t*p,unsigned n,uint64_t val){
 for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(val>>(i*8));
}

static void desc(uint8_t*p,uint64_t base,unsigned type,uint64_t n,uint64_t attr){
 put(p,4,type);put(p+8,8,base);put(p+24,8,n);put(p+32,8,attr);
}

static uint32_t pci(void*ctx,uint8_t bus,uint8_t dev,uint8_t fn,uint8_t off){
 assert(ctx==&b&&bus==2&&dev==3&&!fn&&!(off&3));
 return cfg[off/4];
}

/* Shim only the privileged bus-register probe; use real VM and range checks. */
enum dmar_identity dmar_native_prepare(const struct boot_info*boot,struct vm*v,int owned,
                                      struct dmar_native_probe*p){
 assert(boot==&b&&v==&vm&&owned&&p==&platform.probe);
 probes++;
 *p=(struct dmar_native_probe){v,&boot->acpi.wlan_dmar};
 return dmar_state;
}

int dmar_native_read(void*ctx,uint64_t addr,unsigned off,uint32_t*out){
 const struct dmar_native_probe*p=ctx;
 assert(p==&platform.probe&&p->vm==&vm&&p->guard==&b.acpi.wlan_dmar&&addr==0xfed90000&&off==0x1c);
 reg_reads++;
 *out=dmar_state==DMAR_IDENTITY?0:0x80000000u;
 return 1;
}

static int prepare(int owns){
 return iwl8265_platform_prepare(&platform,&dma,&b,&vm,&mem,&inv,pci,&b,owns);
}
static void reset(void){
 memset(map,0,sizeof map);memset(cfg,0,sizeof cfg);
 b=(struct boot_info){0};
 b.memory_map=map;b.map_size=sizeof map;b.descriptor_size=40;
 b.wlan=(struct iwl_native_seed){
  .found=1,.bus=2,.slot=3,.base=0xd0000000,.length=8192,
  .class_revision=0x02800078,.bar_low=0xd0000004
 };
 mem=(struct physmem){.free_pages=2000};
 platform=(struct iwl8265_native_platform){0};dma=(struct iwl8265_native_dma){0};
 probes=reg_reads=0;dmar_state=DMAR_IDENTITY;
 inv.count=inv.total=1;
 inv.devices[0]=(struct pci_device){.bus=2,.slot=3,.vendor=0x8086,.device=0x24fd};
 cfg[0]=IWL8265_PCI_ID;cfg[1]=1<<20;cfg[2]=b.wlan.class_revision;cfg[4]=b.wlan.bar_low;
 cfg[0x34/4]=0x40;cfg[0x40/4]=1; /* Quiet D0. */
 assert(vm_init(&vm,tables,32));
}

static uint64_t* lookup_entry(unsigned addr,int target){
 uint64_t*t=tables[0];
 for(int shift=39;shift>=12;shift-=9){
  uint64_t*e=&t[((uint64_t)addr>>shift)&511];
  assert(*e&VM_P);
  if(shift==target)return e;
  assert(!(*e&VM_LARGE));
  t=(uint64_t*)(uintptr_t)(*e&VM_ADDR);
 }
 assert(0);return 0;
}

int main(void){
 reset();desc(map,0x200000,7,1024,8|0x4000);
 assert(vm_map(&vm,0x200000,0x400000,0));
 assert(prepare(1)&&probes==1&&!reg_reads&&dma.ctx==&platform&&dma.mem==&mem&&
        dma.dmar==&b.acpi.wlan_dmar&&!dma.base&&!dma.live);
 uint32_t status=UINT32_MAX;
 assert(dma.regs(dma.ctx,0xfed90000,0x1c,&status)&&!status);
 dmar_state=DMAR_ACTIVE;
 assert(dma.regs(dma.ctx,0xfed90000,0x1c,&status)&&status==0x80000000u&&reg_reads==2);
 assert(!prepare(1)&&probes==1);
 assert(dma.view(dma.ctx,0x3ff000,8192)==(void*)(uintptr_t)0x3ff000);
 assert(!dma.view(dma.ctx,0x3ff001,8192));
 assert(!dma.view(dma.ctx,0xfffff000ULL,8192));
 *lookup_entry(0x400000,21)|=1ULL<<12; /* Nonzero large-page PAT index. */
 assert(!dma.view(dma.ctx,0x3ff000,8192));
 *lookup_entry(0x400000,21)&=~(1ULL<<12);
 *lookup_entry(0x400000,21)&=~VM_W;
 assert(!dma.view(dma.ctx,0x3ff000,8192));
 *lookup_entry(0x400000,21)|=VM_W;
 desc(map+40,0x400000,7,1,8);
 assert(!dma.view(dma.ctx,0x3ff000,8192)); /* Overlapping records. */
 memset(map+40,0,40);
 desc(map,0x200000,7,1024,0);
 assert(!dma.view(dma.ctx,0x3ff000,8192)); /* Firmware doesn't promise WB. */
 desc(map,0x200000,7,1024,8|0x20000);
 assert(!dma.view(dma.ctx,0x3ff000,8192)); /* Firmware marks RAM read-only. */
 desc(map,0x200000,7,1024,8|(1ULL<<63));
 assert(!dma.view(dma.ctx,0x3ff000,8192)); /* Firmware runtime region. */
 desc(map,0x200000,7,511,8);
 assert(!dma.view(dma.ctx,0x3fe000,8192)); /* One page beyond descriptor end. */

 reset();assert(!prepare(0)&&!probes);
 dmar_state=DMAR_ACTIVE;
 assert(!prepare(1)&&probes==1&&!dma.view&&!vm_lookup(&vm,b.wlan.base,0,0));
 reset();cfg[1]|=4;
 assert(!prepare(1)&&!probes);
 reset();desc(map,0x700000,7,2,8);
 assert(vm_map(&vm,0x700000,4096,0)&&vm_map(&vm,0x701000,4096,VM_UC));
 assert(prepare(1)&&dma.view(dma.ctx,0x700000,4096));
 assert(!dma.view(dma.ctx,0x700000,8192)); /* Mixed cache modes. */
 uint64_t*leaf=lookup_entry(0x700000,12),saved=*leaf;
 *leaf|=1ULL<<7;assert(!dma.view(dma.ctx,0x700000,4096));
 *leaf=saved^(1ULL<<12);assert(!dma.view(dma.ctx,0x700000,4096)); /* Nonidentity. */
 *leaf=saved;*lookup_entry(0x700000,39)&=~VM_W;
 assert(!dma.view(dma.ctx,0x700000,4096)); /* Read-only parent. */
 puts("PASS: native DMA platform rejects live-policy, BAR aliases, and unproven CPU buffers");
}
