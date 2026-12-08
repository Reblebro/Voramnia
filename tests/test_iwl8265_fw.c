#include "iwl8265_fw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static size_t offset;
static unsigned char buf[IWL8265_LIMIT];
static const uint32_t test_cpu_sep=0xffffcccc, test_page_sep=0xaaaabbbb;
static void write32(unsigned char*p,uint32_t x){
 for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(x>>(8*i));
}
static void add(unsigned type,unsigned n,uint32_t first){
 write32(buf+offset,type);write32(buf+offset+4,n);offset+=8;
 if(n>=4)write32(buf+offset,first);
 offset+=(n+3)&~3u;
}
static void make_fixture(unsigned api){
 memset(buf,0,512);
 write32(buf+4,0x0a4c5749u);offset=88;
 add(27,4,2);
 add(36,12,api);
 for(unsigned kind=19;kind<=20;kind++){
  add(kind,5,0x408000);
  add(kind,4,test_cpu_sep);
  add(kind,8,0x808000);
  add(kind,4,test_page_sep);
  add(kind,8,0xc08000);
 }
 add(5534,1,0);  /* Ignored extension still needs valid padding. */
}
int main(int argc,char**argv){
 struct iwl8265_image out;
 struct pci_inventory pci={0};
 pci.count=pci.total=1;
 pci.devices[0]=(struct pci_device){.vendor=0x8086,.device=0x24fd,.baseclass=2,.subclass=0x80};
 assert(iwl8265_identify(&pci)==&pci.devices[0]);
 pci.devices[0].device++;assert(!iwl8265_identify(&pci));pci.devices[0].device--;
 pci.devices[1]=pci.devices[0];pci.count=pci.total=2;assert(!iwl8265_identify(&pci));
 pci.count=1;assert(!iwl8265_identify(&pci));
 make_fixture(36);
 assert(iwl8265_parse(buf,offset,&out));assert(out.used==6&&out.cpus==2&&out.api==36);
 assert(!iwl8265_parse(buf,offset-1,&out)&&!out.used);
 write32(buf+92,0xffffffff);
 assert(!iwl8265_parse(buf,offset,&out)&&!out.used);
 make_fixture(35);assert(!iwl8265_parse(buf,offset,&out)&&!out.used);
 make_fixture(36);write32(buf+128,0xffffffff);assert(!iwl8265_parse(buf,offset,&out));
 puts("PASS: 8265 PCI match, TLV bounds, split images, short padding and wrong API");
 if(argc==2){
  FILE *f=fopen(argv[1],"rb");assert(f);
  size_t len=fread(buf,1,sizeof buf,f);int eof=fgetc(f);fclose(f);
  assert(len&&eof==EOF&&iwl8265_parse(buf,len,&out));
  for(unsigned i=0;i<out.used;i++)assert((uint64_t)out.span[i].offset+out.span[i].length<=len);
  printf("PASS: official 8265 API-%u fixture, %u cores, %u data spans, %zu bytes\n",
         out.api,out.cpus,out.used,len);
 }
 return 0;
}
