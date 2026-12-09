#include "iwl8265_route.h"

enum {MASTER=4,MEM=2,INTX_OFF=0x400,IWL_ID=0x24fd8086};
static uint32_t cfg(const struct iwl8265_route *r,const struct pcie_target *d,unsigned reg){
 return r->io->read(r->io->ctx,d->bus,d->slot,d->function,(uint8_t)reg);
}
static int identity(const struct iwl8265_route*r){
 return cfg(r,&r->root,0)==r->root.id&&cfg(r,&r->root,8)==r->root.classrev&&
        (cfg(r,&r->root,0xc)>>16&0x7f)==1&&
        (cfg(r,&r->root,0x18)&0xffffffu)==r->buses&&
        cfg(r,&r->endpoint,0)==r->endpoint.id&&cfg(r,&r->endpoint,8)==r->endpoint.classrev;
}
static int link_ready(const struct iwl8265_route*r,unsigned exp){
 const unsigned link=cfg(r,&r->root,exp+0x10)>>16;
 /* 8265 is Gen1 x1. Reject training or no live status. */
 return (link&(0x3ffu|(1u<<11)))==0x11;
}
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
/* Scope this exception to the exact dedicated WLAN route observed on the
 * owner's ThinkPad. A Slot Implemented flag is not a Hot-Plug Capable flag.
 * Never write slot, power, hot-plug or interrupt registers. */
static enum iwl8265_route_detail fixed_slot_snapshot(const struct iwl8265_route*r,
                                      unsigned exp,uint32_t *cap,uint32_t *state){
 if(r->root.id!=0x9d108086u||r->root.classrev!=0x060400f1u||r->root.slot!=0x1c||
    r->root.function||r->root.bus||r->buses!=0x020200u||
    r->endpoint.bus!=2||r->endpoint.slot||r->endpoint.function||
    r->endpoint.classrev!=0x02800078u)return IWL_ROUTE_SLOT;
 uint32_t live_exp=cfg(r,&r->root,exp);
 if(live_exp==UINT32_MAX)return IWL_ROUTE_READ;
 if((live_exp&0x01ff00ffu)!=0x01420010u)return IWL_ROUTE_SLOT;
 *cap=cfg(r,&r->root,exp+0x14);
 *state=cfg(r,&r->root,exp+0x18);
 if(*cap==UINT32_MAX||*state==UINT32_MAX)return IWL_ROUTE_READ;
 if(*cap&0x60u)return IWL_ROUTE_SLOT_HOTPLUG;
 if(*cap&0x2001fu)return IWL_ROUTE_SLOT_HARDWARE;
 /* Permit only the two inert indicator fields; no control writes. */
 if(*state&0xfc3fu)return IWL_ROUTE_SLOT_CONTROLS;
 /* Require installed presence. Only historical presence/DLL changes may
    already be latched; they must stay unchanged, never acknowledged. */
 const uint32_t status=*state>>16;
 if(!(status&0x40u)||(status&~0x148u))return IWL_ROUTE_SLOT_STATUS;
 return IWL_ROUTE_DETAIL_NONE;
}
static int slot_unchanged(const struct iwl8265_route *r){
 if(!r->fixed_slot)return 1;
 uint32_t cap=0,state=0;
 return !fixed_slot_snapshot(r,r->exp,&cap,&state)&&cap==r->slot_cap&&state==r->slot_state;
}
#endif
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
enum { PCI_IRQ_ASSERTED=1u<<19 };
static int irq_controls_quiet(const struct iwl8265_route*r){
 if(!r->pm)return 0;
 const uint32_t pm=cfg(r,&r->root,r->pm),power=cfg(r,&r->root,r->pm+4);
 if((pm&255u)!=1u||power==UINT32_MAX||(power&0x8103u))return 0;
 if(r->msi){
  const uint32_t msi=cfg(r,&r->root,r->msi);
  if((msi&255u)!=5u||(msi&(1u<<16)))return 0;
 }
 if(r->msix){
  const uint32_t msix=cfg(r,&r->root,r->msix);
  if((msix&255u)!=0x11u||(msix&(1u<<31)))return 0;
 }
 return 1;
}
/* Caller supplies the root Command variant for this exact transition.
 * The endpoint must remain non-mastering while a bridge mask is changed. */
static enum iwl8265_route_detail irq_quiet(const struct iwl8265_route*r,uint16_t root_word,
                                          int require_endpoint_mask){
 if(!identity(r)||!r->fixed_slot||!slot_unchanged(r)||!link_ready(r,r->exp))
  return IWL_ROUTE_IRQ_POLICY;
 const uint32_t root=cfg(r,&r->root,4),ep=cfg(r,&r->endpoint,4);
 const unsigned pin=(cfg(r,&r->root,0x3c)>>8)&255u;
 const uint32_t ctl=cfg(r,&r->root,r->exp+0x1c);
 if(root==UINT32_MAX||ep==UINT32_MAX||ctl==UINT32_MAX)return IWL_ROUTE_READ;
 if((uint16_t)root!=root_word||(ep&MASTER)||pin!=r->pin||(ctl&15u))
  return IWL_ROUTE_IRQ_POLICY;
 if((root|ep)&PCI_IRQ_ASSERTED)return IWL_ROUTE_IRQ_PENDING;
 if(require_endpoint_mask&&!(ep&INTX_OFF))return IWL_ROUTE_ENDPOINT_IRQ;
 if(!irq_controls_quiet(r))return IWL_ROUTE_IRQ_POLICY;
 return IWL_ROUTE_DETAIL_NONE;
}
#endif
static enum iwl8265_route_detail route_caps(struct iwl8265_route*r,unsigned *exp){
 const unsigned quiet=!(r->original&MASTER);
 uint32_t command=cfg(r,&r->root,4);
 if((uint16_t)command==UINT16_MAX)return IWL_ROUTE_READ;
 if((uint16_t)command!=r->original)return IWL_ROUTE_IDENTITY;
 if(!(command&(1u<<20)))return IWL_ROUTE_BAD_CAPS;
 unsigned p=cfg(r,&r->root,0x34)&255u,power=0;
 uint64_t seen=0;
 *exp=0;
 while(p){
  if(p<0x40||p>0xfc||(p&3)||(seen&(1ull<<(p>>2))))return IWL_ROUTE_BAD_CAPS;
  seen|=1ull<<(p>>2);
  uint32_t v=cfg(r,&r->root,p);
  if(v==UINT32_MAX)return IWL_ROUTE_READ;
  switch(v&255){
  case 1:{
   if(++power!=1||p>0xf8)return IWL_ROUTE_BAD_CAPS;
   const uint32_t pm=cfg(r,&r->root,p+4);
   if(pm==UINT32_MAX)return IWL_ROUTE_READ;
   if(pm&3u)return IWL_ROUTE_POWER_STATE; /* Never wake the root port. */
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
   r->pm=(uint8_t)p;
#endif
   break;
  }
  case 5:
   if(quiet&&(v&(1u<<16)))return IWL_ROUTE_MSI;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
   if(quiet&&r->msi)return IWL_ROUTE_BAD_CAPS;
   r->msi=(uint8_t)p;
#endif
   break;
  case 0x11:
   if(quiet&&(v&(1u<<31)))return IWL_ROUTE_MSIX;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
   if(quiet&&r->msix)return IWL_ROUTE_BAD_CAPS;
   r->msix=(uint8_t)p;
#endif
   break;
  case 0x10:
   if(*exp||p>0xe0||((v>>20)&15)!=4)return IWL_ROUTE_BAD_CAPS;
   if(quiet){
    if(v&(1u<<24)){
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
     enum iwl8265_route_detail why=fixed_slot_snapshot(r,p,&r->slot_cap,&r->slot_state);
     if(why)return why;
     r->fixed_slot=1;
#else
     return IWL_ROUTE_SLOT;
#endif
    }
    const uint32_t controls=cfg(r,&r->root,p+0x1c);
    if(controls==UINT32_MAX)return IWL_ROUTE_READ;
    if(controls&15u)return IWL_ROUTE_ROOT_EVENTS;
   }
   *exp=p;
   break;
  }
  p=(v>>8)&255;
 }
 const unsigned pin=(cfg(r,&r->root,0x3c)>>8)&255u;
 if(pin>4||!*exp)return IWL_ROUTE_BAD_CAPS;
 if(quiet&&power!=1)return IWL_ROUTE_NO_PM;
 if(quiet&&!(command&INTX_OFF)&&pin){
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
  if(!r->fixed_slot)return IWL_ROUTE_INTX;
  r->pin=(uint8_t)pin;
  r->irq_required=1;
  r->masked=r->original|INTX_OFF;
  r->active=r->masked|MASTER;
#else
  return IWL_ROUTE_INTX;
#endif
 }
 if(!link_ready(r,*exp))return IWL_ROUTE_LINK;
 return IWL_ROUTE_DETAIL_NONE;
}
static enum iwl8265_route_detail isolated(const struct iwl8265_route*r){
 if(r->root.bus||r->buses!=((uint32_t)r->endpoint.bus<<16|(uint32_t)r->endpoint.bus<<8))
  return IWL_ROUTE_BUS_RANGE;
 /* Check all functions, including hidden multifunction configurations. */
 for(unsigned s=0;s<32;s++)for(unsigned f=0;f<8;f++){
  struct pcie_target d={.bus=r->endpoint.bus,.slot=(uint8_t)s,.function=(uint8_t)f};
  const uint32_t id=cfg(r,&d,0);
  if(s==r->endpoint.slot&&f==r->endpoint.function){
   if(id!=r->endpoint.id)return IWL_ROUTE_IDENTITY;
  }else if(id!=UINT32_MAX)return IWL_ROUTE_SIBLING;
 }
 return IWL_ROUTE_DETAIL_NONE;
}

static enum iwl8265_route_detail inspect(struct iwl8265_route*r,const struct iwl8265_route_io*io,
                                         const struct pci_inventory*inv,const struct pcie_target*endpoint){
 if(!io||!io->read||!endpoint||endpoint->id!=IWL_ID||
    !pcie_upstream(inv,endpoint->bus,io->read,io->ctx,&r->root)||r->root.bus)
  return IWL_ROUTE_TOPOLOGY;
 if((r->root.id&65535)!=0x8086||(r->root.id>>16)<0x9d10||(r->root.id>>16)>0x9d1b)
  return IWL_ROUTE_ROOT_ID;
 r->io=io;r->endpoint=*endpoint;
 r->buses=cfg(r,&r->root,0x18)&0xffffffu;
 const uint16_t command=(uint16_t)cfg(r,&r->root,4),ep=(uint16_t)cfg(r,&r->endpoint,4);
 if(command==UINT16_MAX||ep==UINT16_MAX)return IWL_ROUTE_READ;
 if(!(command&MEM))return IWL_ROUTE_MEM_OFF;
 if(ep&MASTER)return IWL_ROUTE_ENDPOINT_ON;
 if(!identity(r))return IWL_ROUTE_IDENTITY;
 r->original=command;r->active=command|MASTER;
 unsigned exp=0;
 enum iwl8265_route_detail rejected=route_caps(r,&exp);
 if(rejected)return rejected;
 r->exp=(uint8_t)exp;
 if(command&MASTER)return IWL_ROUTE_DETAIL_NONE; /* Leave existing forwarding alone. */
 rejected=isolated(r);
 if(rejected)return rejected;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 if(r->irq_required)return irq_quiet(r,r->original,0);
#endif
 return identity(r)?IWL_ROUTE_DETAIL_NONE:IWL_ROUTE_IDENTITY;
}

enum iwl8265_route_detail iwl8265_route_inspect(const struct iwl8265_route_io*io,
                        const struct pci_inventory*inv,const struct pcie_target*endpoint){
 struct iwl8265_route view={0};
 return inspect(&view,io,inv,endpoint);
}

int iwl8265_route_open(struct iwl8265_route*r,const struct iwl8265_route_io*io,
                        const struct pci_inventory*inv,const struct pcie_target*endpoint){
 if(!r||r->io)return 0;
 r->result=IWL_ROUTE_REFUSED;
 r->detail=io&&io->change?inspect(r,io,inv,endpoint):IWL_ROUTE_READ;
 if(r->detail)return 0;
 if(r->original&MASTER){r->result=IWL_ROUTE_ALREADY_OPEN;return 1;}
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
 if(!slot_unchanged(r)){r->detail=IWL_ROUTE_SLOT_STATUS;return 0;}
#endif
 uint16_t prior=r->original;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 if(r->irq_required){
  r->detail=irq_quiet(r,r->original,1);
  if(r->detail)return 0;
  r->irq_attempted=1;
  if(!io->change(io->ctx,&r->root,r->original,r->masked)||
     irq_quiet(r,r->masked,1)!=IWL_ROUTE_DETAIL_NONE){
   r->result=IWL_ROUTE_CHANGED;return 0;
  }
  prior=r->masked;
 }
#endif
 r->attempted=1;
 if(!io->change(io->ctx,&r->root,prior,r->active)||!identity(r)||
    (uint16_t)cfg(r,&r->root,4)!=r->active
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
    ||!slot_unchanged(r)
#endif
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
    ||(r->irq_required&&irq_quiet(r,r->active,1)!=IWL_ROUTE_DETAIL_NONE)
#endif
   ){
  r->result=IWL_ROUTE_CHANGED;
  return 0;
 }
 r->owned=1;r->result=IWL_ROUTE_OPENED;return 1;
}

int iwl8265_route_ready(struct iwl8265_route*r){
 if(!r||!r->io||r->closed||
    (r->result!=IWL_ROUTE_ALREADY_OPEN&&r->result!=IWL_ROUTE_OPENED))return 0;
 if(identity(r)&&(uint16_t)cfg(r,&r->root,4)==r->active&&link_ready(r,r->exp)
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
    &&slot_unchanged(r)
#endif
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
    &&(!r->irq_required||(irq_controls_quiet(r)&&
        (cfg(r,&r->root,r->exp+0x1c)&15u)==0))
#endif
   )return 1;
 r->result=IWL_ROUTE_CHANGED;return 0;
}

int iwl8265_route_close(struct iwl8265_route*r,int endpoint_quiet){
 if(!r)return 0;
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 if(r->irq_attempted){
  if(r->closed)return !r->owned;
  r->closed=1;
  if(identity(r)&&!isolated(r)){
   uint16_t now=(uint16_t)cfg(r,&r->root,4);
   if(now==r->active&&r->attempted){
    if(!r->io->change(r->io->ctx,&r->root,r->active,r->masked)||!identity(r)||
       (uint16_t)cfg(r,&r->root,4)!=r->masked)goto held;
    now=r->masked;
   }
   if(now==r->original&&!r->attempted){r->owned=0;return 1;}
   if(now==r->masked&&endpoint_quiet&&irq_quiet(r,r->masked,0)==IWL_ROUTE_DETAIL_NONE&&
      r->io->change(r->io->ctx,&r->root,r->masked,r->original)&&identity(r)&&
      (uint16_t)cfg(r,&r->root,4)==r->original){
    r->owned=0;return 1;
   }
  }
 held:
  r->owned=1;r->result=IWL_ROUTE_RESTORE_UNCERTAIN;return 0;
 }
#else
 (void)endpoint_quiet;
#endif
 if(!r->attempted)return 1; /* Never touch a firmware-owned setting. */
 if(r->closed)return !r->owned;
 r->closed=1;
 if(identity(r)&&!isolated(r)){
  const uint16_t now=(uint16_t)cfg(r,&r->root,4);
  if(now==r->original||(now==r->active&&
       r->io->change(r->io->ctx,&r->root,r->active,r->original)&&identity(r)&&
       (uint16_t)cfg(r,&r->root,4)==r->original)){
   r->owned=0;return 1;
  }
 }
 r->owned=1;r->result=IWL_ROUTE_RESTORE_UNCERTAIN;return 0;
}
