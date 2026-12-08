#include "iwl8265_probe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct pci {
 void*p0,*p1;
 status (*read)(struct pci*,unsigned,uint8_t,uint64_t,size_t,void*);
 status (*write)(struct pci*,unsigned,uint8_t,uint64_t,size_t,void*);
 void*io0,*io1;
 status (*cfg)(struct pci*,unsigned,uint32_t,size_t,void*);
 void*unused[8];
 status (*attrs)(struct pci*,unsigned,uint64_t,uint64_t*);
 status (*bar)(struct pci*,uint8_t,uint64_t*,void**);
};
struct protocol_user {handle agent,controller;uint32_t attr,count;};
static unsigned dev,img,second;
static handle candidates[]={&dev,&second};
static uint8_t descriptor[46];
static uint32_t gp;
static uint16_t cmd;
static unsigned dev_count,open_count,close_count,held,bound,old_bus_master,gp_writes,mem_reads;
static unsigned enable_count,disable_count,disable_fails,enable_fails,bar_fails,rev_fails,remain_asleep;
static unsigned waits,elapsed,force_cleanup,claim_fails,info_fails,child_services;
static struct protocol_user owner;
static status get_cfg(struct pci*p,unsigned width,uint32_t off,size_t n,void*v){
 (void)p;assert(n==1);
 if(off==0&&width==2){*(uint32_t*)v=IWL8265_PCI_ID;return 0;}
 if(off==8&&width==2){*(uint32_t*)v=IWL8265_PCI_NETWORK_OTHER<<8;return 0;}
 if(off==4&&width==1){*(uint16_t*)v=cmd;return 0;}
 assert(0);return 1;
}
static status read_mem(struct pci*p,unsigned w,uint8_t b,uint64_t off,size_t n,void*v){
 (void)p;assert(w==2&&b==0&&n==1&&(cmd&2)&&!(cmd&4));mem_reads++;
 if(off==IWL8265_CSR_REV){if(rev_fails)return 1;*(uint32_t*)v=0x230;}
 else{assert(off==IWL8265_CSR_GP);*(uint32_t*)v=gp;}
 return 0;
}
static status write_mem(struct pci*p,unsigned w,uint8_t b,uint64_t off,size_t n,void*v){
 (void)p;assert(held&&w==2&&b==0&&n==1&&(cmd&2)&&!(cmd&4));
 assert(off==IWL8265_CSR_GP);
 uint32_t next=*(uint32_t*)v;
 assert(((next^gp)&~4u)==0);
 gp_writes++;
 if(force_cleanup&&gp_writes==2)return 1;
 gp=next;
 return 0;
}
static status attrs(struct pci*p,unsigned op,uint64_t attr,uint64_t*value){
 (void)p;assert(held);
 if(op==0){*value=(cmd&2?0x200:0)|(old_bus_master?0x400:0);return 0;}
 if(op==4){*value=0x200;return 0;}
 assert(attr==0x200&&!value);
 if(op==2){enable_count++;cmd|=2;return enable_fails;}
 assert(op==3);
 disable_count++;
 if(disable_fails)return 1;
 cmd&=~2u;return 0;
}
static status read_bar(struct pci*p,uint8_t index,uint64_t*bits,void**resource){
 (void)p;assert(held&&index==0&&!bits);
 if(bar_fails)return 1;
 *resource=descriptor;
 return 0;
}
static struct pci io={.read=read_mem,.write=write_mem,.cfg=get_cfg,.attrs=attrs,.bar=read_bar};
static status locate(unsigned kind,const struct guid*g,void*k,size_t*n,handle**h){
 assert(kind==2&&g->a==0x4cf5b200&&!k);
 *n=dev_count;*h=candidates;return 0;
}
static status get(handle h,const struct guid*g,void**v){
 assert(h==&dev||h==&second);
 if(g->a==0x4cf5b200){*v=&io;return 0;}
 unsigned bit=g->a==0xda55bc9?IWL_REPORT_WIFI:g->a==0x1b0fb9bf?IWL_REPORT_WIFI2:IWL_REPORT_SNP;
 if(h==&second&&(child_services&bit)){*v=&io;return 0;}
 return 1;
}
static status info(handle h,const struct guid*g,struct protocol_user**v,size_t*n){
 assert(h==&dev&&g->a==0x4cf5b200);
 if(info_fails)return 1;
 owner=(struct protocol_user){.attr=bound,.count=1,.controller=&second};
 *n=!!bound;*v=bound?&owner:0;
 return 0;
}
static status open_by_driver(handle h,const struct guid*g,void**v,handle image,handle controller,uint32_t kind){
 assert(h==&dev&&controller==&dev&&image==&img&&g->a==0x4cf5b200&&kind==0x10);
 assert(!held&&!bound);
 open_count++;if(claim_fails)return 1;
 held=1;*v=&io;return 0;
}
static status close_by_driver(handle h,const struct guid*g,handle image,handle controller){
 assert(h==&dev&&controller==&dev&&image==&img&&g->a==0x4cf5b200&&held);
 held=0;close_count++;return 0;
}
static status release(void*v){assert(v==candidates||v==&owner||v==descriptor);return 0;}
static status wait(size_t us){
 assert(held&&(us==2||us==100));
 elapsed+=(unsigned)us;
 if(!remain_asleep&&++waits>=3)gp|=1;
 return 0;
}
static struct boot_services bs;
static struct system_table sys={.boot=&bs};
static void reset(void){
 bs.fn[6]=release;bs.fn[16]=get;bs.fn[28]=wait;bs.fn[32]=open_by_driver;
 bs.fn[33]=close_by_driver;bs.fn[34]=info;bs.fn[36]=locate;
 dev_count=1;held=bound=old_bus_master=gp_writes=mem_reads=0;
 open_count=close_count=enable_count=disable_count=0;
 disable_fails=enable_fails=bar_fails=rev_fails=remain_asleep=force_cleanup=0;
 child_services=claim_fails=info_fails=0;waits=elapsed=cmd=0;gp=0x8000000;
 memset(descriptor,0,sizeof descriptor);
 descriptor[0]=0x8a;descriptor[1]=43;
 descriptor[17]=0x80;descriptor[39]=0x10; /* 0x80000000, 4096 bytes */
}
static void report_check(void){
 struct iwl8265_report r;
 char buf[IWL_REPORT_TEXT_CAP];
 reset();bound=0x10|8;cmd=6;child_services=IWL_REPORT_WIFI2|IWL_REPORT_SNP;
 efi_iwl8265_report(&sys,&r);
 assert(r.matches==1&&r.owners_known&&r.drivers==1&&r.children==1&&!r.exclusive);
 assert(r.pci_flags==7&&r.services==6&&!open_count&&!enable_count&&!gp_writes&&!mem_reads);
 const size_t n=iwl8265_report_text(buf,sizeof buf,IWL_CLOCK_DRIVER_BOUND,&r);
 const char expected[]="VORA-WIFI1 T=10 R=09 N=01 O=01 D=01 C=01 X=00 P=07 S=06";
 assert(n==sizeof expected-1&&!strcmp(buf,expected));
 assert(!iwl8265_report_text(buf,1,IWL_CLOCK_DRIVER_BOUND,&r));
 assert(!iwl8265_report_text(buf,sizeof buf,IWL_CLOCK_NOT_RUN,&r));
 reset();bound=0x10;child_services=7;
 efi_iwl8265_report(&sys,&r);
 assert(!r.children&&!r.services);
 reset();dev_count=2;
 efi_iwl8265_report(&sys,&r);
 assert(r.matches==2&&!r.owners_known&&!r.pci_flags&&!r.services);
 reset();info_fails=1;
 efi_iwl8265_report(&sys,&r);
 assert(r.matches==1&&!r.owners_known);
 puts("PASS: local Wi-Fi report covers only counts and controller-linked capabilities, no state change");
}
int main(void){
 report_check();
 reset();assert(efi_iwl8265_probe(&sys)==IWL_FOUND&&!mem_reads&&!held);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_READY);
 assert(!cmd&&!held&&open_count==1&&close_count==1);
 assert(gp==0x8000001&&gp_writes==2&&enable_count==1&&disable_count==1&&elapsed==202);
 reset();remain_asleep=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_TIMEOUT);
 assert(!cmd&&!held&&gp==0x8000000&&elapsed==25002);
 reset();cmd=2;gp|=1;
 assert(efi_iwl8265_probe(&sys)==IWL_REGISTERS_READ);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_READY);
 assert(cmd==2&&!enable_count&&!disable_count&&!gp_writes);
 reset();cmd=2;gp|=8;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_MAC_BUSY&&!gp_writes);
 reset();gp|=4;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_READY&&!gp_writes&&(gp&4));
 reset();dev_count=2;
 assert(efi_iwl8265_inspect(&sys)==IWL_CLOCK_MULTIPLE);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_MULTIPLE&&!open_count);
 reset();dev_count=0;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_NOT_FOUND&&!open_count);
 reset();bound=0x10;
 assert(efi_iwl8265_inspect(&sys)==IWL_CLOCK_DRIVER_BOUND&&!open_count&&!gp_writes);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_DRIVER_BOUND&&!open_count);
 reset();bound=0x08;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_DRIVER_BOUND&&!open_count);
 reset();cmd=4;
 assert(efi_iwl8265_inspect(&sys)==IWL_CLOCK_MASTER_ENABLED&&!mem_reads&&!open_count);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_MASTER_ENABLED&&!enable_count&&!mem_reads&&cmd==4&&!held);
 reset();old_bus_master=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_MASTER_ENABLED&&!enable_count&&!mem_reads);
 reset();claim_fails=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_CLAIM_FAILED&&open_count==1&&!enable_count&&!mem_reads);
 reset();info_fails=1;
 assert(efi_iwl8265_inspect(&sys)==IWL_CLOCK_OWNER_UNKNOWN);
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_OWNER_UNKNOWN&&!open_count&&!enable_count);
 reset();bar_fails=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_NO_BAR&&!enable_count&&!mem_reads);
 reset();descriptor[39]=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_NO_BAR&&!enable_count&&!mem_reads);
 reset();rev_fails=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_NO_MMIO&&!cmd&&disable_count==1&&!gp_writes);
 reset();enable_fails=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_NO_MMIO&&!cmd&&disable_count==1&&!mem_reads);
 reset();disable_fails=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_CLEANUP&&!held);
 reset();force_cleanup=1;
 assert(efi_iwl8265_clock_test(&img,&sys)==IWL_CLOCK_CLEANUP&&!cmd&&!held);
 puts("PASS: guarded 8265 PCI ownership, memory BAR, clock readiness and timeout, restore and refusal paths");
}
