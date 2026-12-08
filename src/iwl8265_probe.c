#include "iwl8265_probe.h"

int iwl8265_registers(uint16_t cmd,iwl8265_read read,void*ctx,uint32_t*rev,uint32_t*gp){
 if(!rev||!gp)return 0;
 *rev=*gp=0;
 if(!(cmd&2)||!read)return 0;
 uint32_t r=0,g=0;
 if(!read(ctx,IWL8265_CSR_REV,&r)||!r||r==UINT32_MAX||
    !read(ctx,IWL8265_CSR_GP,&g)||g==UINT32_MAX)return 0;
 *rev=r;*gp=g;
 return 1;
}

enum iwl8265_clock_result iwl8265_clock_try(iwl8265_read read,iwl8265_write write,
                                             iwl8265_wait wait,void*ctx){
 /* Intel legacy CSR_GP_CNTRL: INIT_DONE starts D0-active clock
  * stabilization. Never assert MAC_ACCESS_REQ or reset in this probe. */
 enum { MAC_READY=1, INIT_DONE=4, ACCESS_REQ=8, SLEEPING=16 };
 uint32_t rev=0,gp=0;
 if(!read||!write||!wait)return IWL_CLOCK_UNAVAILABLE;
 if(!iwl8265_registers(2,read,ctx,&rev,&gp))return IWL_CLOCK_NO_MMIO;
 if(gp&ACCESS_REQ)return IWL_CLOCK_MAC_BUSY;
 if((gp&(MAC_READY|SLEEPING))==MAC_READY)return IWL_CLOCK_READY;
 const int changed=!(gp&INIT_DONE);
 enum iwl8265_clock_result result=IWL_CLOCK_NO_MMIO;
 if((!changed||write(ctx,IWL8265_CSR_GP,gp|INIT_DONE))&&wait(ctx,2)){
  result=IWL_CLOCK_TIMEOUT;
  for(unsigned i=0;i<=250;i++){
   if(!read(ctx,IWL8265_CSR_GP,&gp)||gp==UINT32_MAX){result=IWL_CLOCK_NO_MMIO;break;}
   if((gp&(MAC_READY|SLEEPING))==MAC_READY){result=IWL_CLOCK_READY;break;}
   if(i<250&&!wait(ctx,100)){result=IWL_CLOCK_NO_MMIO;break;}
  }
 }
 if(changed){
  if(!read(ctx,IWL8265_CSR_GP,&gp)||gp==UINT32_MAX)return IWL_CLOCK_CLEANUP;
  if(gp&INIT_DONE){
   if(!write(ctx,IWL8265_CSR_GP,gp&~(uint32_t)INIT_DONE)||
      !read(ctx,IWL8265_CSR_GP,&gp)||gp==UINT32_MAX||(gp&INIT_DONE))
    return IWL_CLOCK_CLEANUP;
  }
 }
 return result;
}

size_t iwl8265_report_text(char*dst,size_t cap,enum iwl8265_clock_result result,
                          const struct iwl8265_report*r){
 if(!dst||!r||cap<IWL_REPORT_TEXT_CAP||result<=IWL_CLOCK_NOT_RUN||result>IWL_CLOCK_OWNER_UNKNOWN)
  return 0;
 static const char prefix[]="VORA-WIFI1 T=10";
 static const char fields[]="RNODCXPS";
 unsigned values[]={(unsigned)result,r->matches,!!r->owners_known,r->drivers,r->children,
                    r->exclusive,r->pci_flags&7,r->services&7};
 size_t pos=0;
 while(prefix[pos]){dst[pos]=prefix[pos];pos++;}
 for(unsigned i=0;i<sizeof values/sizeof values[0];i++){
  unsigned value=values[i]>99?99:values[i];
  dst[pos++]=' ';dst[pos++]=fields[i];dst[pos++]='=';
  dst[pos++]=(char)('0'+value/10);dst[pos++]=(char)('0'+value%10);
 }
 dst[pos]=0;return pos;
}

#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "uefi_pci_io.h"
typedef status (*find_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*get_protocol)(handle,const struct guid*,void**);
typedef status (*open_protocol)(handle,const struct guid*,void**,handle,handle,uint32_t);
typedef status (*close_protocol)(handle,const struct guid*,handle,handle);
typedef status (*free_pool_fn)(void*);
typedef status (*stall_fn)(size_t);
struct open_info {handle agent,controller;uint32_t attributes,count;};
typedef status (*get_open_info)(handle,const struct guid*,struct open_info**,size_t*);
enum { BS_FREE=6,BS_HANDLE=16,BS_STALL=28,BS_OPEN=32,BS_CLOSE=33,BS_OPEN_INFO=34,BS_LOCATE=36,
       OPEN_BY_CHILD=8,OPEN_BY_DRIVER=0x10,OPEN_EXCLUSIVE=0x20,ATTR_GET=0,ATTR_ENABLE=2,ATTR_DISABLE=3,
       ATTR_SUPPORTED=4,ATTR_MEM=0x200,ATTR_BME=0x400 };
static const struct guid pci_guid={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};
_Static_assert(sizeof(struct open_info)==24,"UEFI protocol ownership ABI");
struct clock_link {struct pci_io*p;stall_fn delay;};
static int read_csr(void*ctx,uint32_t off,uint32_t*v){
 struct pci_io*p=((struct clock_link*)ctx)->p;
 return p->mem_read&&p->mem_read(p,2,0,off,1,v)==0;
}
static int write_csr(void*ctx,uint32_t off,uint32_t v){
 struct pci_io*p=((struct clock_link*)ctx)->p;
 return p->mem_write&&p->mem_write(p,2,0,off,1,&v)==0;
}
static int wait_csr(void*ctx,unsigned us){return ((struct clock_link*)ctx)->delay(us)==0;}
static int is_card(struct pci_io*p){
 uint32_t id=0,cls=0;
 return p&&p->cfg_read&&p->cfg_read(p,2,0,1,&id)==0&&id==IWL8265_PCI_ID&&
        p->cfg_read(p,2,8,1,&cls)==0&&(cls>>8)==IWL8265_PCI_NETWORK_OTHER;
}
static unsigned find_card(struct boot_services*b,struct pci_io**match,handle*device){
 if(!b->fn[BS_LOCATE]||!b->fn[BS_HANDLE]||!b->fn[BS_FREE])return 0;
 size_t count=0;handle*handles=0;
 if(((find_handles)b->fn[BS_LOCATE])(2,&pci_guid,0,&count,&handles)!=0||!handles)return 0;
 unsigned matches=0;
 if(count<=384)for(size_t i=0;i<count;i++){
  struct pci_io*p=0;
  if(((get_protocol)b->fn[BS_HANDLE])(handles[i],&pci_guid,(void**)&p)==0&&is_card(p)){
   *match=p;*device=handles[i];matches++;
  }
 }
 ((free_pool_fn)b->fn[BS_FREE])(handles);
 return matches;
}
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*s){
 struct pci_io*p=0;handle device=0;
 unsigned matches=find_card(s->boot,&p,&device);
 if(!matches)return IWL_NOT_FOUND;
 struct clock_link link={.p=p};
 uint16_t cmd=0;uint32_t rev=0,gp=0;
 if(matches==1&&p->cfg_read(p,1,4,1,&cmd)==0&&
    iwl8265_registers(cmd,read_csr,&link,&rev,&gp))return IWL_REGISTERS_READ;
 return IWL_FOUND;
}
static enum iwl8265_clock_result check_owner(struct boot_services*b,handle device){
 if(!b->fn[BS_OPEN_INFO]||!b->fn[BS_FREE])return IWL_CLOCK_OWNER_UNKNOWN;
 struct open_info*info=0;size_t count=0;
 if(((get_open_info)b->fn[BS_OPEN_INFO])(device,&pci_guid,&info,&count)!=0)
  return IWL_CLOCK_OWNER_UNKNOWN;
 enum iwl8265_clock_result result=IWL_CLOCK_NOT_RUN;
 if(count>128||(count&&!info))result=IWL_CLOCK_OWNER_UNKNOWN;
 for(size_t i=0;!result&&i<count;i++)
  if(info[i].attributes&(OPEN_BY_CHILD|OPEN_BY_DRIVER|OPEN_EXCLUSIVE))result=IWL_CLOCK_DRIVER_BOUND;
 if(info)((free_pool_fn)b->fn[BS_FREE])(info);
 return result;
}
enum iwl8265_clock_result efi_iwl8265_inspect(struct system_table*s){
 struct pci_io*p=0;handle device=0;
 unsigned matches=find_card(s->boot,&p,&device);
 if(!matches)return IWL_CLOCK_NOT_FOUND;
 if(matches!=1)return IWL_CLOCK_MULTIPLE;
 enum iwl8265_clock_result owner=check_owner(s->boot,device);
 if(owner)return owner;
 uint16_t command=0;
 if(p->cfg_read(p,1,4,1,&command)!=0||command==UINT16_MAX)return IWL_CLOCK_NO_MMIO;
 return command&4?IWL_CLOCK_MASTER_ENABLED:IWL_CLOCK_NOT_RUN;
}
static unsigned services_on(struct boot_services*b,handle dev){
 static const struct guid protocols[]={
  {0x0da55bc9,0x45f8,0x4bb4,{0x87,0x19,0x52,0x24,0xf1,0x8a,0x4d,0x45}},
  {0x1b0fb9bf,0x699d,0x4fdd,{0xa7,0xc3,0x25,0x46,0x68,0x1b,0xf6,0x3b}},
  {0xa19832b9,0xac25,0x11d3,{0x9a,0x2d,0,0x90,0x27,0x3f,0xc1,0x4d}}
 };
 unsigned bits=0;
 for(unsigned i=0;i<3;i++){
  void*p=0;
  if(((get_protocol)b->fn[BS_HANDLE])(dev,&protocols[i],&p)==0&&p)bits|=1u<<i;
 }
 return bits;
}
void efi_iwl8265_report(struct system_table*s,struct iwl8265_report*r){
 struct boot_services*b=s->boot;
 r->matches=r->owners_known=r->drivers=r->children=r->exclusive=r->pci_flags=r->services=0;
 struct pci_io*p=0;handle device=0;
 r->matches=find_card(b,&p,&device);
 if(r->matches!=1)return;
 uint16_t cmd=0;
 if(p->cfg_read(p,1,4,1,&cmd)==0&&cmd!=UINT16_MAX)
  r->pci_flags=IWL_REPORT_CFG_KNOWN|(cmd&6);
 r->services=services_on(b,device);
 if(!b->fn[BS_OPEN_INFO])return;
 struct open_info*info=0;size_t count=0;
 if(((get_open_info)b->fn[BS_OPEN_INFO])(device,&pci_guid,&info,&count)!=0)return;
 if(count<=128&&(!count||info)){
  r->owners_known=1;
  for(size_t i=0;i<count;i++){
   uint32_t a=info[i].attributes;
   if(a&OPEN_BY_DRIVER)r->drivers++;
   if(a&OPEN_EXCLUSIVE)r->exclusive++;
   if(a&OPEN_BY_CHILD){
    r->children++;
    if(info[i].controller&&info[i].controller!=device)r->services|=services_on(b,info[i].controller);
   }
  }
 }
 if(info)((free_pool_fn)b->fn[BS_FREE])(info);
}
static int memory_bar(struct pci_io*p,free_pool_fn release){
 uint8_t*resource=0;uint64_t length=0,base=0;
 if(!p->bar_attributes||p->bar_attributes(p,0,0,(void**)&resource)!=0||!resource)return 0;
 /* QWORD ACPI memory descriptor (UEFI GetBarAttributes). Require the
  * assigned BAR rather than sizing it by destructively writing all ones. */
 if(resource[0]==0x8a&&resource[1]==43&&resource[2]==0&&resource[3]==0){
  for(unsigned i=0;i<8;i++){
   base|=(uint64_t)resource[14+i]<<(i*8);length|=(uint64_t)resource[38+i]<<(i*8);
  }
 }
 release(resource);
 return base!=0&&length>=4096&&base<=UINT64_MAX-length;
}
enum iwl8265_clock_result efi_iwl8265_clock_test(handle image,struct system_table*s){
 struct boot_services*b=s->boot;
 if(!image||!b->fn[BS_OPEN]||!b->fn[BS_CLOSE]||!b->fn[BS_OPEN_INFO]||!b->fn[BS_STALL])
  return IWL_CLOCK_UNAVAILABLE;
 struct pci_io*p=0;handle device=0;
 unsigned matches=find_card(b,&p,&device);
 if(!matches)return IWL_CLOCK_NOT_FOUND;
 if(matches!=1)return IWL_CLOCK_MULTIPLE;
 enum iwl8265_clock_result owner=check_owner(b,device);
 if(owner)return owner;
 void*iface=0;
 /* Do not use EXCLUSIVE: it could disconnect an existing firmware driver. */
 if(((open_protocol)b->fn[BS_OPEN])(device,&pci_guid,&iface,image,device,OPEN_BY_DRIVER)!=0)
  return IWL_CLOCK_CLAIM_FAILED;
 enum iwl8265_clock_result result=IWL_CLOCK_UNAVAILABLE;
 unsigned enabled=0;
 uint16_t command=0,before=0;
 uint64_t current=0,supported=0;
 p=iface;
 if(!is_card(p)||!p->attributes||!p->mem_read||!p->mem_write)goto out;
 if(p->cfg_read(p,1,4,1,&before)!=0||before==UINT16_MAX)goto out;
 if(p->attributes(p,ATTR_GET,0,&current)!=0)goto out;
 if((before&4)||(current&ATTR_BME)){result=IWL_CLOCK_MASTER_ENABLED;goto out;}
 if(!memory_bar(p,(free_pool_fn)b->fn[BS_FREE])){result=IWL_CLOCK_NO_BAR;goto out;}
 if(!!(before&2)!=!!(current&ATTR_MEM)){result=IWL_CLOCK_NO_MMIO;goto out;}
 if(!(before&2)){
  result=IWL_CLOCK_NO_MMIO;
  if(p->attributes(p,ATTR_SUPPORTED,0,&supported)!=0||!(supported&ATTR_MEM))goto out;
  enabled=1; /* Recheck and restore even if firmware reports an error. */
  if(p->attributes(p,ATTR_ENABLE,ATTR_MEM,0)!=0)goto out;
 }
 result=IWL_CLOCK_NO_MMIO;
 if(p->cfg_read(p,1,4,1,&command)!=0||command==UINT16_MAX||!(command&2))goto out;
 if(command&4){result=IWL_CLOCK_MASTER_ENABLED;goto out;}
 struct clock_link link={p,(stall_fn)b->fn[BS_STALL]};
 result=iwl8265_clock_try(read_csr,write_csr,wait_csr,&link);
out:
 if(enabled){
  const int disabled=p->attributes(p,ATTR_DISABLE,ATTR_MEM,0)==0;
  if(p->cfg_read(p,1,4,1,&command)!=0||command==UINT16_MAX||
     (command&6)!=(before&6)||!disabled||
     p->attributes(p,ATTR_GET,0,&supported)!=0||((supported^current)&(ATTR_MEM|ATTR_BME)))
   result=IWL_CLOCK_CLEANUP;
 }
 if(((close_protocol)b->fn[BS_CLOSE])(device,&pci_guid,image,device)!=0)result=IWL_CLOCK_CLEANUP;
 return result;
}
#endif
