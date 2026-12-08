#include "uefi_pci_io.h"
#include "iwl8265_native.h"
#include "iwl8265_probe.h"

typedef status (*locate_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*query_protocol)(handle,const struct guid*,void**,handle,handle,uint32_t);
typedef status (*release_pool)(void*);
typedef status (*pci_location)(struct pci_io*,size_t*,size_t*,size_t*,size_t*);
static const struct guid pci_guid={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};

void efi_iwl_native_seed(struct system_table*s,struct iwl_native_seed*out){
 *out=(struct iwl_native_seed){0};
 struct boot_services*b=s->boot;
 if(!b->fn[6]||!b->fn[32]||!b->fn[36])return;
 size_t n=0;handle*all=0;
 if(((locate_handles)b->fn[36])(2,&pci_guid,0,&n,&all)!=0||!all)return;
 release_pool release=(release_pool)b->fn[6];
 struct pci_io*only=0;
 int ok=n>0&&n<=384;
 for(size_t i=0;ok&&i<n;i++){
  struct pci_io*p=0;
  uint32_t id=0;
  /* GET_PROTOCOL with no agent is a query, not a driver claim or Stop. */
  ok=((query_protocol)b->fn[32])(all[i],&pci_guid,(void**)&p,0,0,2)==0&&p&&p->cfg_read&&
     p->cfg_read(p,2,0,1,&id)==0&&(id&65535u)!=65535u;
  if(!ok||id!=IWL8265_PCI_ID)continue;
  if(only){ok=0;break;}
  only=p;
 }
 if(release(all)!=0||!ok||!only||!only->location||!only->bar_attributes)return;
 size_t seg=0,bus=0,slot=0,func=0;
 if(((pci_location)only->location)(only,&seg,&bus,&slot,&func)!=0||seg||bus>255||slot>31||func>7)return;
 uint32_t header=0;
 if(only->cfg_read(only,2,8,1,&out->class_revision)!=0||
    (out->class_revision>>8)!=IWL8265_PCI_NETWORK_OTHER||
    only->cfg_read(only,2,12,1,&header)!=0||(header&0x007f0000u)||
    only->cfg_read(only,1,4,1,&out->command)!=0||out->command==UINT16_MAX||
    only->cfg_read(only,2,0x10,1,&out->bar_low)!=0)return;
 if((out->bar_low&7)==4&&only->cfg_read(only,2,0x14,1,&out->bar_high)!=0)return;
 uint8_t*bar=0;
 if(only->bar_attributes(only,0,0,(void**)&bar)!=0||!bar)return;
 const int valid=iwl_native_bar(out,bar,46);
 if(release(bar)!=0||!valid)return;
 out->bus=(uint8_t)bus;out->slot=(uint8_t)slot;out->function=(uint8_t)func;out->found=1;
}
