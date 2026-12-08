#include "iwl8265_native_clock.h"

enum { MEMORY=2, INTX_DISABLE=0x400 };
struct native_link {
 const struct iwl_native_seed*s;
 const struct iwl_native_clock_ops*ops;
 void*transport;
 uint16_t command;
};
static uint32_t cfg(struct native_link*l,uint8_t reg){
 return l->ops->cfg(l->transport,l->s->bus,l->s->slot,l->s->function,reg);
}
static int same_device(struct native_link*l){
 return cfg(l,0)==IWL8265_PCI_ID&&cfg(l,8)==l->s->class_revision&&cfg(l,0x10)==l->s->bar_low&&
        (!(l->s->bar_low&4)||cfg(l,0x14)==l->s->bar_high);
}
static int still_ready(struct native_link*l){
 /* An unexpected ownership/configuration change blocks all CSR accesses. */
 return same_device(l)&&(uint16_t)cfg(l,4)==l->command;
}
static int read_csr(void*ctx,uint32_t offset,uint32_t*val){
 struct native_link*l=ctx;
 return (offset==IWL8265_CSR_REV||offset==IWL8265_CSR_GP)&&still_ready(l)&&
        l->ops->csr_read(l->transport,l->s->base+offset,val);
}
static int write_csr(void*ctx,uint32_t offset,uint32_t val){
 struct native_link*l=ctx;
 return offset==IWL8265_CSR_GP&&still_ready(l)&&
        l->ops->csr_write(l->transport,l->s->base+offset,val);
}
static int wait_csr(void*ctx,unsigned us){
 struct native_link*l=ctx;
 return still_ready(l)&&l->ops->pause_us(l->transport,us);
}
enum iwl8265_clock_result iwl_native_clock_once(
 const struct iwl_native_seed*s,const struct pci_inventory*inventory,struct vm*v,
 const void*map,size_t map_size,size_t stride,const struct iwl_native_clock_ops*io,void*ctx){
 if(!io||!io->cfg||!io->command||!io->csr_read||!io->csr_write||!io->pause_us)
  return IWL_CLOCK_UNAVAILABLE;
 enum iwl_native_result guard=iwl_native_validate(s,inventory,io->cfg,ctx);
 switch(guard){
 case IWL_NATIVE_MISSING:return IWL_CLOCK_NOT_FOUND;
 case IWL_NATIVE_AMBIGUOUS:return IWL_CLOCK_MULTIPLE;
 case IWL_NATIVE_ACTIVE:return IWL_CLOCK_CLAIM_FAILED;
 case IWL_NATIVE_WINDOW_READY:break;
 default:return IWL_CLOCK_UNAVAILABLE;
 }
 if(!iwl_native_map_clock_page(s,v,map,map_size,stride))return IWL_CLOCK_NO_BAR;
 struct native_link link={s,io,ctx,0};
 const uint16_t saved=(uint16_t)cfg(&link,4);
 if(saved==UINT16_MAX||(saved&5)||!same_device(&link))return IWL_CLOCK_CLAIM_FAILED;
 link.command=(uint16_t)(saved|MEMORY|INTX_DISABLE);
 enum iwl8265_clock_result result=IWL_CLOCK_NO_MMIO;
 int configured=saved==link.command;
 if(!configured)configured=io->command(ctx,s->bus,s->slot,s->function,link.command);
 if(configured&&still_ready(&link))
  result=iwl8265_clock_try(read_csr,write_csr,wait_csr,&link);
 /* Even a failing write may have changed Command. Restore exactly and only if
  * the observed word is ours; never clear someone else's BME or overwrite BARs. */
 if(!same_device(&link))return IWL_CLOCK_CLEANUP;
 const uint16_t live=(uint16_t)cfg(&link,4);
 if(live!=link.command&&live!=saved)return IWL_CLOCK_CLEANUP;
 if(live!=saved&&(!io->command(ctx,s->bus,s->slot,s->function,saved)||
    !same_device(&link)||(uint16_t)cfg(&link,4)!=saved))return IWL_CLOCK_CLEANUP;
 return result;
}
