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
static int route_caps(const struct iwl8265_route*r,int quiet,unsigned *exp){
 uint32_t command=cfg(r,&r->root,4);
 if((uint16_t)command==UINT16_MAX||!(command&(1u<<20)))return 0;
 unsigned p=cfg(r,&r->root,0x34)&255u,power=0;
 uint64_t seen=0;
 *exp=0;
 while(p){
  if(p<0x40||p>0xfc||(p&3)||(seen&(1ull<<(p>>2))))return 0;
  seen|=1ull<<(p>>2);
  uint32_t v=cfg(r,&r->root,p);
  if(v==UINT32_MAX)return 0;
  switch(v&255){
  case 1:
   if(++power!=1||p>0xf8)return 0;
   if((cfg(r,&r->root,p+4)&3)!=0)return 0; /* Never wake the root port. */
   break;
  case 5:if(quiet&&(v&(1u<<16)))return 0;break;
  case 0x11:if(quiet&&(v&(1u<<31)))return 0;break;
  case 0x10:
   if(*exp||p>0xe0||((v>>20)&15)!=4)return 0;
   if(quiet&&((v&(1u<<24))||(cfg(r,&r->root,p+0x1c)&15u)))return 0;
   *exp=p;
   break;
  }
  p=(v>>8)&255;
 }
 /* A previously open root port is left as found. A new grant needs a
    verified D0 power policy and no independently routed legacy IRQ. */
 const unsigned pin=(cfg(r,&r->root,0x3c)>>8)&255u;
 return pin<=4&&*exp&&(!quiet||(power==1&&((command&INTX_OFF)||!pin)))&&link_ready(r,*exp);
}
static int exclusive(const struct iwl8265_route*r){
 if(r->root.bus||r->buses!=((uint32_t)r->endpoint.bus<<16|(uint32_t)r->endpoint.bus<<8))return 0;
 /* Check all functions, including hidden multifunction configurations.
    Anything other than a normal absent-function result is evidence. */
 for(unsigned s=0;s<32;s++)for(unsigned f=0;f<8;f++){
  struct pcie_target d={.bus=r->endpoint.bus,.slot=(uint8_t)s,.function=(uint8_t)f};
  const uint32_t id=cfg(r,&d,0);
  if(s==r->endpoint.slot&&f==r->endpoint.function){
   if(id!=r->endpoint.id)return 0;
  }else if(id!=UINT32_MAX)return 0;
 }
 return 1;
}

int iwl8265_route_open(struct iwl8265_route*r,const struct iwl8265_route_io*io,
                        const struct pci_inventory*inv,const struct pcie_target*endpoint){
 if(!r||r->io)return 0;
 r->result=IWL_ROUTE_REFUSED;
 if(!io||!io->read||!io->change||!endpoint||endpoint->id!=IWL_ID||
    !pcie_upstream(inv,endpoint->bus,io->read,io->ctx,&r->root)||r->root.bus||
    (r->root.id&65535)!=0x8086||(r->root.id>>16)<0x9d10||(r->root.id>>16)>0x9d1b)return 0;
 r->io=io;r->endpoint=*endpoint;
 r->buses=cfg(r,&r->root,0x18)&0xffffffu;
 const uint16_t command=(uint16_t)cfg(r,&r->root,4),ep=(uint16_t)cfg(r,&r->endpoint,4);
 unsigned exp=0;
 if(command==UINT16_MAX||ep==UINT16_MAX||!(command&MEM)||(ep&MASTER)||!identity(r)||
    !route_caps(r,!(command&MASTER),&exp))return 0;
 r->exp=(uint8_t)exp;
 r->original=command;r->active=command|MASTER;
 if(command&MASTER){r->result=IWL_ROUTE_ALREADY_OPEN;return 1;}
 if(!exclusive(r)||!identity(r))return 0;
 r->attempted=1;
 if(!io->change(io->ctx,&r->root,command,r->active)||!identity(r)||
    (uint16_t)cfg(r,&r->root,4)!=r->active){
  r->result=IWL_ROUTE_CHANGED;
  return 0;
 }
 r->owned=1;r->result=IWL_ROUTE_OPENED;return 1;
}

int iwl8265_route_ready(struct iwl8265_route*r){
 if(!r||!r->io||r->closed||
    (r->result!=IWL_ROUTE_ALREADY_OPEN&&r->result!=IWL_ROUTE_OPENED))return 0;
 if(identity(r)&&(uint16_t)cfg(r,&r->root,4)==r->active&&link_ready(r,r->exp))return 1;
 r->result=IWL_ROUTE_CHANGED;return 0;
}

int iwl8265_route_close(struct iwl8265_route*r){
 if(!r)return 0;
 if(!r->attempted)return 1; /* Never touch a firmware-owned setting. */
 if(r->closed)return !r->owned;
 r->closed=1;
 if(identity(r)&&exclusive(r)){
  const uint16_t now=(uint16_t)cfg(r,&r->root,4);
  if(now==r->original||(now==r->active&&
       r->io->change(r->io->ctx,&r->root,r->active,r->original)&&identity(r)&&
       (uint16_t)cfg(r,&r->root,4)==r->original)){
   r->owned=0;return 1;
  }
 }
 r->owned=1;r->result=IWL_ROUTE_RESTORE_UNCERTAIN;return 0;
}
