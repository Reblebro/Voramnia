#include "pcie_ecam.h"
#include "acpi.h"
#include "pcie_aer_read.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(1048576) uint32_t window[2*1024*1024/4];
static _Alignas(4096) uint64_t pages[16][512];
static uint8_t tables[512],descs[80];
static struct vm vm;
static uint32_t config[64],bad;
static void put(uint8_t*p,unsigned n,uint64_t v){
 for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));
}
static void checksum(uint8_t *p,unsigned n,unsigned at){
 uint8_t s=0;p[at]=0;for(unsigned i=0;i<n;i++)s=(uint8_t)(s+p[i]);p[at]=(uint8_t)(0-s);
}
static void mcfg(uint8_t *p,unsigned n){
 memset(p,0,n);memcpy(p,"MCFG",4);put(p+4,4,n);p[8]=1;
 put(p+44,8,(uintptr_t)window);p[54]=p[55]=1;
 checksum(p,n,9);
}
static const uint8_t *resolve(void*ctx,uint64_t addr,size_t n){
 assert(ctx==tables);
 return addr<=sizeof tables&&n<=sizeof tables-addr?tables+addr:0;
}
static uint32_t readcfg(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint8_t o){
 assert(ctx==config&&b==0&&!f&&!(o&3));
 if(s!=0x1c)return bad?config[o/4]:UINT32_MAX;
 return config[o/4];
}
int main(void){
 struct pcie_mcfg c;
 struct pcie_target d={0x24fd8086,0x02800078,1,3,1};
 uint8_t z[76];mcfg(z,60);assert(pcie_mcfg_parse(&c,z,60));
 uint64_t addr=0;
 assert(pcie_mcfg_page(&c,&d,&addr)&&addr==(uintptr_t)window+0x119000);
 z[9]++;assert(!pcie_mcfg_parse(&c,z,60)&&!c.count);
 mcfg(z,76);memcpy(z+60,z+44,16);checksum(z,76,9);
 assert(!pcie_mcfg_parse(&c,z,76)); /* Duplicate physical or bus windows. */
 put(z+68,2,1);checksum(z,76,9);assert(!pcie_mcfg_parse(&c,z,76)); /* Cross-domain alias. */
 mcfg(z,60);put(z+44,8,UINT64_MAX-1048575);checksum(z,60,9);
 assert(!pcie_mcfg_parse(&c,z,60));
 mcfg(z,60);z[54]=2;checksum(z,60,9);assert(!pcie_mcfg_parse(&c,z,60));
 mcfg(z,60);assert(pcie_mcfg_parse(&c,z,60));
 struct pcie_target other=d;other.bus=0;assert(!pcie_mcfg_page(&c,&other,&addr));
 other=d;other.slot=32;assert(!pcie_mcfg_page(&c,&other,&addr));

 /* Parse the same ACPI descriptor through the normal boot entry. */
 uint8_t *r=tables+16,*root=tables+64,*m=tables+128;
 memcpy(r,"RSD PTR ",8);r[15]=2;put(r+20,4,36);put(r+24,8,64);
 checksum(r,20,8);checksum(r,36,32);
 memcpy(root,"XSDT",4);put(root+4,4,44);put(root+36,8,128);checksum(root,44,9);
 mcfg(m,60);
 struct acpi_info acpi;
 acpi_probe(&acpi,16,resolve,tables);assert(acpi.rsdp_valid&&acpi.wlan_mcfg.count==1);
 put(root+4,4,52);put(root+44,8,256);checksum(root,52,9);mcfg(tables+256,60);
 acpi_probe(&acpi,16,resolve,tables);assert(acpi.rsdp_valid&&!acpi.wlan_mcfg.count);

 struct pci_inventory inv={.count=1,.total=1};
 inv.devices[0]=(struct pci_device){.slot=0x1c,.baseclass=6,.subclass=4,.vendor=0x8086,.device=0x9d10};
 config[0]=0x9d108086;config[1]=1u<<20;config[2]=0x06040011;
 config[3]=1u<<16;config[6]=0x30100;config[0x34/4]=0x40;config[0x40/4]=0x00420010;
 struct pcie_target parent;
 assert(pcie_upstream(&inv,1,readcfg,config,&parent)&&parent.slot==0x1c);
 config[6]|=2;assert(!pcie_upstream(&inv,1,readcfg,config,&parent));config[6]&=~2u;
 config[0x40/4]^=4u<<20;assert(!pcie_upstream(&inv,1,readcfg,config,&parent));config[0x40/4]^=4u<<20;
 inv.count=2;assert(!pcie_upstream(&inv,1,readcfg,config,&parent));
 inv.total=2;inv.devices[1]=inv.devices[0];inv.devices[1].slot=0x1d;bad=1;
 assert(!pcie_upstream(&inv,1,readcfg,config,&parent));bad=0;

 assert(pcie_mcfg_page(&c,&d,&addr));
 uint32_t *regs=(uint32_t*)(uintptr_t)addr;
 regs[0]=d.id;regs[2]=d.classrev;regs[0x100/4]=0x10001;regs[0x104/4]=0x4000;
 struct pcie_ecam_view v;assert(vm_init(&vm,pages,16));
 assert(!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40)); /* No whitelist evidence. */
 put(descs,4,7);put(descs+8,8,addr);put(descs+24,8,1);
 assert(!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40)); /* Owned RAM. */
 put(descs,4,11);put(descs+32,8,8);assert(!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40)); /* WB alias. */
 put(descs+32,8,1ull<<63);assert(!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40)); /* Runtime. */
 put(descs+32,8,0);memcpy(descs+40,descs,40);
 assert(!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40)); /* Overlapping descriptors. */
 memset(descs+40,0,40);
 assert(vm_map(&vm,addr,4096,VM_UC)&&!pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40));
 assert(vm_init(&vm,pages,16)&&pcie_ecam_map(&v,&vm,&c,&d,descs,sizeof descs,40));
 uint64_t pa=0,flags=0;
 assert(vm_lookup(&vm,addr,&pa,&flags)&&pa==addr&&(flags&(VM_UC|VM_W))==VM_UC);
 assert(!vm_lookup(&vm,addr-4096,0,0)&&!vm_lookup(&vm,addr+4096,0,0));
 struct pcie_aer_status sample;assert(pcie_ecam_identity(&v)&&pcie_aer_read(pcie_ecam_read32,&v,&sample));
 assert(sample.location==0x100&&sample.uncorrectable==0x4000);
 uint32_t data=0;assert(!pcie_ecam_read32(&v,4096,&data)&&!pcie_ecam_read32(&v,2,&data));
 regs[0]++;assert(!pcie_ecam_identity(&v));regs[0]--;
 assert(pcie_ecam_identity(&v)&&regs[0x104/4]==0x4000);
 puts("PASS: MCFG parsing and ambiguity, upstream attribution, read-only UC ECAM view, exact live identity and unchanged AER");
}
