#include "iwl8265_probe.h"
#include "uefi_pci_io.h"
#include <assert.h>
#include <stdio.h>

static unsigned card,driver,other,application;
static handle handles[]={&card,&other};
static struct guid pci={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};
static struct guid path={0x09576e91,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static struct guid extra={1,2,3,{0}};
static struct guid*protocols[]={&pci,&path,&extra};
static struct iwl_efi_driver_binding binding;
static struct iwl_efi_open_info owners[2],path_user;
static unsigned nhandles,nprotocols,nowners,npusers,stops,stop_error,stop_still_open,stop_makes_busy;
static unsigned get_failure,ownership_error;
static uint16_t command;
static unsigned claims,closed,mmio_writes,linger_on_claim,wrong_claim_card;
static uint8_t bar[46];
static uint32_t gp;
static status cfg_read(struct pci_io*p,unsigned width,uint32_t offset,size_t n,void*v){
 (void)p;assert(n==1);
 if(width==2&&offset==0){*(uint32_t*)v=IWL8265_PCI_ID;return 0;}
 if(width==2&&offset==8){*(uint32_t*)v=IWL8265_PCI_NETWORK_OTHER<<8;return 0;}
 assert(width==1&&offset==4);*(uint16_t*)v=command;return 0;
}
static status mmio_read(struct pci_io*p,unsigned w,uint8_t i,uint64_t off,size_t n,void*v){
 (void)p;assert(w==2&&!i&&n==1&&command==2&&claims==1);
 assert(off==IWL8265_CSR_REV||off==IWL8265_CSR_GP);
 *(uint32_t*)v=off==IWL8265_CSR_REV?0x230:gp;
 return 0;
}
static status mmio_write(struct pci_io*p,unsigned w,uint8_t i,uint64_t off,size_t n,void*v){
 (void)p;assert(w==2&&!i&&n==1&&command==2&&claims==1&&off==IWL8265_CSR_GP);
 const uint32_t next=*(uint32_t*)v;
 assert((next^gp)==4);
 gp=next;mmio_writes++;return 0;
}
static status attributes(struct pci_io*p,unsigned op,uint64_t value,uint64_t*out){
 (void)p;assert(claims==1&&!(command&4));
 if(op==0){*out=command?0x200:0;return 0;}
 if(op==4){*out=0x200;return 0;}
 assert(value==0x200&&!out&&(op==2||op==3));
 command=op==2?2:0;return 0;
}
static status get_bar(struct pci_io*p,uint8_t i,uint64_t*f,void**out){
 (void)p;assert(!i&&!f&&claims==1);*out=bar;return 0;
}
static status stall(size_t us){assert(us==2);gp|=1;return 0;}
static struct pci_io io={.cfg_read=cfg_read,.mem_read=mmio_read,.mem_write=mmio_write,
                        .attributes=attributes,.bar_attributes=get_bar};
static struct pci_io other_pci={.cfg_read=cfg_read};
static status locate(unsigned search,const struct guid*g,void*k,size_t*n,handle**h){
 assert(search==2&&g->a==pci.a&&!k);
 *n=nhandles;*h=handles;return 0;
}
static status get(handle h,const struct guid*g,void**v,handle agent,handle controller,uint32_t attr){
 if(attr==0x10){
  assert(h==&card&&g->a==pci.a&&agent==&application&&controller==&card);
  assert(!claims&&!nowners&&stops==1);
  claims++;
  owners[0]=(struct iwl_efi_open_info){&application,&card,0x10,1};
  nowners=linger_on_claim?2:1;
  *v=wrong_claim_card?&other_pci:&io;
  return 0;
 }
 assert(!agent&&!controller&&attr==2);
 if(g->a==pci.a){
  assert(h==&card||h==&other);
  if(get_failure&&h==&other)return 1;
  *v=&io;return 0;
 }
 assert(g->a==0x18a031abu&&(h==&driver||h==&other));
 *v=&binding;return 0;
}
static status get_on_handle(handle h,const struct guid*g,void**v){
 return get(h,g,v,0,0,2);
}
static status release(void*v){
 assert(v==(void*)handles||v==(void*)protocols||v==(void*)owners||v==&path_user||v==bar);return 0;
}
static status list_protocols(handle h,struct guid***gs,size_t*n){
 assert(h==&card);*n=nprotocols;*gs=protocols;return 0;
}
static status open_info(handle h,const struct guid*g,struct iwl_efi_open_info**rs,size_t*n){
 assert(h==&card);
 if(ownership_error)return 1;
 if(g->a==pci.a){*n=nowners;*rs=owners;}
 else{assert(g->a==path.a);*n=npusers;*rs=&path_user;}
 return 0;
}
static status stop(handle h,handle d,handle child){
 assert(h==&card&&d==&driver&&!child);
 stops++;
 if(stop_error)return 1;
 if(!stop_still_open)nowners=0;
 if(stop_makes_busy)command=4;
 return 0;
}
static status close(handle h,const struct guid*g,handle agent,handle controller){
 assert(h==&card&&g->a==pci.a&&agent==&application&&controller==&card);
 assert(claims==1&&!closed);closed++;nowners=0;return 0;
}
static struct boot_services bs={.fn={[6]=release,[16]=get_on_handle,[28]=stall,[31]=stop,[32]=get,[33]=close,[34]=open_info,
                                      [35]=list_protocols,[36]=locate}};
static status binding_stop(struct iwl_efi_driver_binding*b,handle c,size_t n,handle*children){
 (void)b;(void)c;(void)n;(void)children;assert(0 && "Call the firmware service, not Stop directly");return 1;
}
static struct system_table sys={.boot=&bs};
static struct iwl8265_stop_plan plan;
static void fixture(void){
 nhandles=nowners=1;nprotocols=2;
 npusers=command=stops=stop_error=stop_still_open=stop_makes_busy=0;
 get_failure=ownership_error=0;sys.cin=0;
 claims=closed=mmio_writes=linger_on_claim=wrong_claim_card=0;gp=0;
 bar[0]=0x8a;bar[1]=43;bar[17]=0x80;bar[39]=0x10;
 binding.image=binding.binding=&driver;binding.stop=binding_stop;
 owners[0]=(struct iwl_efi_open_info){&driver,&card,0x10,1};
 owners[1]=(struct iwl_efi_open_info){&other,&other,8,1};
 path_user=(struct iwl_efi_open_info){&other,&card,2,1};
 plan=(struct iwl8265_stop_plan){0};
}
static void ready(void){
 assert(efi_iwl8265_stop_plan(&application,&sys,&plan));
 assert(plan.device==&card&&plan.pci==&io&&plan.driver==&driver&&!stops);
}
static void declined(void){
 assert(!efi_iwl8265_stop_plan(&application,&sys,&plan));
 assert(!plan.device&&!plan.driver&&!plan.pci&&!stops);
}
int main(void){
 fixture();ready();
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,0)==IWL_STOP_DECLINED&&!stops);
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_DECLINED&&!stops);
 fixture();ready();
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_RELEASED);
 assert(stops==1&&!nowners&&!command&&!plan.driver);
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_DECLINED&&stops==1);
 fixture();nhandles=2;declined();
 fixture();nhandles=2;get_failure=1;declined();
 fixture();nprotocols=3;declined();
 fixture();nowners=2;declined();
 fixture();npusers=1;declined();
 fixture();npusers=1;path_user=(struct iwl_efi_open_info){&other,0,1,1};ready();
 fixture();npusers=1;path_user=(struct iwl_efi_open_info){&other,&card,1,1};declined();
 fixture();ownership_error=1;declined();
 fixture();sys.cin=&card;declined();
 fixture();binding.binding=&other;declined();
 fixture();binding.stop=0;declined();
 fixture();owners[0].attributes=0x30;declined();
 fixture();owners[0].attributes=8;declined();
 fixture();owners[0].count=2;declined();
 fixture();command=4;declined();
 fixture();command=2;declined();
 fixture();ready();owners[0].agent=&other;binding.image=binding.binding=&other;
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_DECLINED&&!stops);
 fixture();ready();command=4;
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_DECLINED&&!stops);
 fixture();ready();stop_error=1;
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_RESTART_REQUIRED&&stops==1);
 fixture();ready();stop_still_open=1;
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_RESTART_REQUIRED&&stops==1);
 fixture();ready();stop_makes_busy=1;
 assert(efi_iwl8265_stop_confirm(&application,&sys,&plan,1)==IWL_STOP_RESTART_REQUIRED&&stops==1);
 enum iwl8265_stop_result outcome;
 fixture();
 assert(efi_iwl8265_boot_clock_once(&application,&sys,&outcome)==IWL_CLOCK_READY&&outcome==IWL_STOP_RELEASED);
 assert(stops==1&&claims==1&&closed==1&&mmio_writes==2&&!command&&gp==1);
 fixture();stop_still_open=1;
 assert(efi_iwl8265_boot_clock_once(&application,&sys,&outcome)==IWL_CLOCK_CLEANUP);
 assert(outcome==IWL_STOP_RESTART_REQUIRED&&!claims&&!mmio_writes);
 fixture();nhandles=0;
 assert(efi_iwl8265_boot_clock_once(&application,&sys,&outcome)==IWL_CLOCK_NOT_FOUND);
 assert(outcome==IWL_STOP_DECLINED&&!stops&&!claims);
 fixture();linger_on_claim=1;
 assert(efi_iwl8265_boot_clock_once(&application,&sys,&outcome)==IWL_CLOCK_CLAIM_FAILED);
 assert(outcome==IWL_STOP_RELEASED&&closed==1&&!mmio_writes);
 fixture();wrong_claim_card=1;
 assert(efi_iwl8265_boot_clock_once(&application,&sys,&outcome)==IWL_CLOCK_CLAIM_FAILED);
 assert(outcome==IWL_STOP_RELEASED&&closed==1&&!mmio_writes);
 puts("PASS: exact firmware release to non-DMA clock test, with memory decode restored");
 puts("PASS: exact one-shot firmware stop; stale, active, ambiguous and uncertain states refuse");
}
