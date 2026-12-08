#include "iwl8265_probe.h"

int iwl8265_registers(uint16_t cmd,iwl8265_read read,void*ctx,uint32_t*rev,uint32_t*gp){
 if(!rev||!gp)return 0;
 *rev=*gp=0;
 if(!(cmd&2)||!read)return 0; /* Do not turn on PCI memory decode ourselves. */
 uint32_t r=0,g=0;
 if(!read(ctx,IWL8265_CSR_REV,&r)||!r||r==UINT32_MAX||
    !read(ctx,IWL8265_CSR_GP,&g)||g==UINT32_MAX)return 0;
 *rev=r;*gp=g;
 return 1;
}

#ifdef VORAMNIA_FIRMWARE_DESKTOP
struct pci_io {
 void*poll_mem,*poll_io;
 status (*mem_read)(struct pci_io*,unsigned,uint8_t,uint64_t,size_t,void*);
 void*mem_write,*io_read,*io_write;
 status (*cfg_read)(struct pci_io*,unsigned,uint32_t,size_t,void*);
};
typedef status (*find_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*get_protocol)(handle,const struct guid*,void**);
typedef status (*free_pool_fn)(void*);
static const struct guid pci_guid={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};
_Static_assert(offsetof(struct pci_io,cfg_read)==48,"UEFI PCI I/O ABI");
static int read_csr(void*ctx,uint32_t off,uint32_t*value){
 struct pci_io*p=ctx;
 return p->mem_read&&p->mem_read(p,2,0,off,1,value)==0;
}
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*s){
 struct boot_services*b=s->boot;
 if(!b->fn[36]||!b->fn[16]||!b->fn[6])return IWL_NOT_FOUND;
 size_t count=0;handle*handles=0;
 if(((find_handles)b->fn[36])(2,&pci_guid,0,&count,&handles)!=0||!handles)return IWL_NOT_FOUND;
 struct pci_io*match=0;unsigned matches=0;
 if(count<=384)for(size_t i=0;i<count;i++){
  struct pci_io*p=0;
  if(((get_protocol)b->fn[16])(handles[i],&pci_guid,(void**)&p)!=0||!p||!p->cfg_read)continue;
  uint32_t id=0,cls=0;
  if(p->cfg_read(p,2,0,1,&id)==0&&id==IWL8265_PCI_ID&&
     p->cfg_read(p,2,8,1,&cls)==0&&(cls>>8)==IWL8265_PCI_NETWORK_OTHER){
   match=p;matches++;
  }
 }
 ((free_pool_fn)b->fn[6])(handles);
 if(!matches)return IWL_NOT_FOUND;
 uint16_t cmd=0;uint32_t rev=0,gp=0;
 if(matches==1&&match->cfg_read(match,1,4,1,&cmd)==0&&
    iwl8265_registers(cmd,read_csr,match,&rev,&gp))return IWL_REGISTERS_READ;
 return IWL_FOUND;
}
#endif
