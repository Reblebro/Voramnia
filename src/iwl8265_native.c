#include "iwl8265_native.h"
#include "iwl8265_probe.h"

enum { COMMAND_IO=1, COMMAND_MASTER=4, NEEDS_QUIESCENT=COMMAND_IO|COMMAND_MASTER };
static uint64_t le(const uint8_t*p,size_t n){
 uint64_t v=0;for(size_t i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static int bar_values(const struct iwl_native_seed*s){
 const uint32_t kind=s->bar_low&7;
 if((kind!=0&&kind!=4)||(kind==0&&s->bar_high)||s->bar_low==UINT32_MAX)return 0;
 const uint64_t addr=(uint64_t)s->bar_high<<32|(s->bar_low&~15u);
 return addr==s->base&&addr>=0x100000&&addr<VM_LIMIT&&s->length>=4096&&
        s->length<=VM_LIMIT-addr&&!(s->length&(s->length-1))&&!(addr&(s->length-1))&&
        (kind==4||s->length<=(1ULL<<32)-addr);
}
int iwl_native_bar(struct iwl_native_seed*s,const uint8_t*d,size_t n){
 if(!s)return 0;
 s->base=s->length=0;
 /* UEFI QWORD memory descriptor. Do not size the BAR by writing to it.
  * This first kernel path supports only identity-translated PCI resources. */
 if(!d||n<46||d[0]!=0x8a||d[1]!=43||d[2]||d[3]||le(d+30,8))return 0;
 s->base=le(d+14,8);s->length=le(d+38,8);
 if(!bar_values(s)){s->base=s->length=0;return 0;}
 return 1;
}
static enum iwl_native_result caps_ok(const struct iwl_native_seed*s,pci_read rd,void*ctx,uint32_t cmd,struct iwl_native_pci_errors*errors){
 if(!(cmd&(1u<<20)))return IWL_NATIVE_CAPS_UNKNOWN; /* Standard capability list absent. */
 unsigned offset=rd(ctx,s->bus,s->slot,s->function,0x34)&255u;
 uint64_t seen=0;int pm=0,d0=0,exp=0;
 for(unsigned step=0;offset;step++){
  if(step>=48||offset<0x40||offset>0xfc||(offset&3)||(seen&(1ull<<(offset/4))))
   return IWL_NATIVE_CAPS_UNKNOWN;
  seen|=1ull<<(offset/4);
  uint32_t h=rd(ctx,s->bus,s->slot,s->function,(uint8_t)offset);
  if(h==UINT32_MAX)return IWL_NATIVE_CAPS_UNKNOWN;
  switch(h&255){
  case 1:{
   if(pm||offset>0xf8)return IWL_NATIVE_CAPS_UNKNOWN;
   const uint32_t pmcsr=rd(ctx,s->bus,s->slot,s->function,(uint8_t)(offset+4));
   if(pmcsr==UINT32_MAX)return IWL_NATIVE_CAPS_UNKNOWN;
   pm=1;d0=(pmcsr&3)==0;break;
  }
  case 5:if(h&(1u<<16))return IWL_NATIVE_ACTIVE;break; /* MSI enable. */
  case 0x11:if(h&(1u<<31))return IWL_NATIVE_ACTIVE;break; /* MSI-X enable. */
  case 0x10:if(errors){
   if(exp||offset>0xf4)return IWL_NATIVE_CAPS_UNKNOWN;
   const uint32_t control_status=rd(ctx,s->bus,s->slot,s->function,(uint8_t)(offset+8));
   if(control_status==UINT32_MAX)return IWL_NATIVE_CAPS_UNKNOWN;
   errors->pcie=(control_status>>16)&15u;
   exp=1;
  }break;
  }
  offset=(h>>8)&255u;
 }
 if(!pm||(errors&&!exp))return IWL_NATIVE_CAPS_UNKNOWN;
 return d0?IWL_NATIVE_WINDOW_READY:IWL_NATIVE_POWERED_DOWN;
}
enum iwl_native_result iwl_native_validate(const struct iwl_native_seed*s,const struct pci_inventory*list,
                                          pci_read rd,void*ctx){
 if(!list||!rd||list->count>PCI_MAX||list->count!=list->total)return IWL_NATIVE_AMBIGUOUS;
 unsigned matches=0;const struct pci_device*one=0;
 for(unsigned n=0;n<list->count;n++){
  const struct pci_device*p=&list->devices[n];
  if(p->vendor==(IWL8265_PCI_ID&65535)&&p->device==(IWL8265_PCI_ID>>16)){
   one=p;matches++;
  }
 }
 if(!matches)return IWL_NATIVE_MISSING;
 if(matches!=1)return IWL_NATIVE_AMBIGUOUS;
 if(!s||!s->found||!bar_values(s))return IWL_NATIVE_NO_SEED;
 if(one->bus!=s->bus||one->slot!=s->slot||one->func!=s->function||
    s->slot>31||s->function>7||(s->class_revision>>8)!=IWL8265_PCI_NETWORK_OTHER||
    rd(ctx,s->bus,s->slot,s->function,0)!=IWL8265_PCI_ID||
    rd(ctx,s->bus,s->slot,s->function,8)!=s->class_revision||
    (rd(ctx,s->bus,s->slot,s->function,12)&0x007f0000u))
  return IWL_NATIVE_ID_CHANGED;
 if(rd(ctx,s->bus,s->slot,s->function,0x10)!=s->bar_low||
    ((s->bar_low&4)&&rd(ctx,s->bus,s->slot,s->function,0x14)!=s->bar_high))
  return IWL_NATIVE_BAR_CHANGED;
 const uint32_t cmd=rd(ctx,s->bus,s->slot,s->function,4);
 if((uint16_t)cmd==UINT16_MAX||s->command==UINT16_MAX||
    ((cmd|s->command)&NEEDS_QUIESCENT))return IWL_NATIVE_ACTIVE;
 return caps_ok(s,rd,ctx,cmd,0);
}

/* Used only after the one-shot transport has verified the inventory and
 * taken responsibility for the exact command word. Recheck identity, PM,
 * BAR and MSI state without rejecting the BME bit that this test owns. */
int iwl_native_same_function(const struct iwl_native_seed*s,pci_read rd,void*ctx){
 return s&&rd&&s->found&&s->slot<32&&s->function<8&&bar_values(s)&&
    rd(ctx,s->bus,s->slot,s->function,0)==IWL8265_PCI_ID&&
    rd(ctx,s->bus,s->slot,s->function,8)==s->class_revision&&
    rd(ctx,s->bus,s->slot,s->function,0x10)==s->bar_low&&
    (!(s->bar_low&4)||rd(ctx,s->bus,s->slot,s->function,0x14)==s->bar_high);
}
int iwl_native_command_state(const struct iwl_native_seed*s,pci_read rd,void*ctx,uint16_t*out){
 if(!out||!iwl_native_same_function(s,rd,ctx))return 0;
 uint32_t v=rd(ctx,s->bus,s->slot,s->function,4);
 if((uint16_t)v==UINT16_MAX||((uint16_t)v&COMMAND_IO)||
    caps_ok(s,rd,ctx,v,0)!=IWL_NATIVE_WINDOW_READY)return 0;
 *out=(uint16_t)v;return 1;
}
int iwl_native_pci_snapshot(const struct iwl_native_seed*s,pci_read rd,void*ctx,
                            struct iwl_native_pci_errors*out){
 if(!out||!iwl_native_same_function(s,rd,ctx))return 0;
 const uint32_t status=rd(ctx,s->bus,s->slot,s->function,4);
 struct iwl_native_pci_errors sample={(uint16_t)((status>>16)&0xf900u),0};
 if((uint16_t)status==UINT16_MAX||((uint16_t)status&COMMAND_IO)||
    caps_ok(s,rd,ctx,status,&sample)!=IWL_NATIVE_WINDOW_READY)return 0;
 *out=sample;
 return 1;
}
unsigned iwl_native_pci_delta(const struct iwl_native_pci_errors*before,
                              const struct iwl_native_pci_errors*after){
 if(!before||!after)return 0;
 const unsigned legacy=after->legacy&~before->legacy;
 return 1|((legacy&0x8100)?2:0)|((legacy&0x3800)?4:0)|((legacy&0x4000)?8:0)|
        (((after->pcie&~before->pcie)&15u)<<4);
}
static int native_map_bar(const struct iwl_native_seed*s,struct vm*v,const void*map,
                          size_t len,size_t stride,uint64_t bytes){
 if(!s||!s->found||!bar_values(s)||s->length<bytes||!v||!v->used||!map||
    stride<40||!len||len%stride||len/stride>8192)return 0;
 /* Check every page before installing any mapping, including the Flow Handler
  * on page two. Never borrow another mapping even when it already looks UC. */
 for(uint64_t at=s->base;at<s->base+bytes;at+=4096)
  if(vm_lookup(v,at,0,0))return 0;
 const uint8_t*m=map;
 for(size_t i=0;i<len;i+=stride){
  const uint8_t*d=m+i;
  uint64_t start=le(d+8,8),count=le(d+24,8),attr=le(d+32,8);
  if(!count)continue;
  if((start&4095)||count>(UINT64_MAX-start)/4096)return 0;
  if(s->base<start+count*4096&&start<s->base+bytes&&
     (le(d,4)!=11||(attr&(1ull<<63))))return 0;
 }
 if(!vm_map(v,s->base,bytes,VM_UC))return 0;
 for(uint64_t at=s->base;at<s->base+bytes;at+=4096){
  uint64_t addr=0,flags=0;
  if(!vm_lookup(v,at,&addr,&flags)||addr!=at||(flags&(VM_W|VM_UC))!=(VM_W|VM_UC))
   return 0;
 }
 return 1;
}
int iwl_native_map_clock_page(const struct iwl_native_seed*s,struct vm*v,const void*map,
                              size_t len,size_t stride){
 return native_map_bar(s,v,map,len,stride,4096);
}
int iwl_native_map_flow_pages(const struct iwl_native_seed*s,struct vm*v,const void*map,
                              size_t len,size_t stride){
 return native_map_bar(s,v,map,len,stride,8192);
}
