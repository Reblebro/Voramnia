#include "pcie_ecam.h"

static uint64_t le(const uint8_t*p,unsigned n){
 uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(i*8);return v;
}
static uint64_t bus(unsigned n){return (uint64_t)n<<20;}
static int good_window(const struct pcie_mcfg_window *w){
 return w->base>=bus(1)&&w->base<VM_LIMIT&&!(w->base&(bus(1)-1))&&
        w->first<=w->last&&bus((unsigned)w->last+1)<=VM_LIMIT-w->base;
}
int pcie_mcfg_parse(struct pcie_mcfg *out,const void *table,size_t n){
 if(!out)return 0;
 out->count=0;
 const uint8_t *a=table;
 if(!a||n<60||(n-44)%16||n>44+16*PCIE_MCFG_MAX||
    le(a,4)!=0x4746434du||le(a+4,4)!=n||le(a+36,8))return 0;
 uint8_t sum=0;for(size_t i=0;i<n;i++)sum=(uint8_t)(sum+a[i]);
 if(sum)return 0;
 unsigned used=0;
 for(size_t i=44;i<n;i+=16){
  const struct pcie_mcfg_window w={le(a+i,8),(uint16_t)le(a+i+8,2),a[i+10],a[i+11]};
  if(le(a+i+12,4)||!good_window(&w))return 0;
  for(unsigned j=0;j<used;j++){
   const struct pcie_mcfg_window *p=&out->windows[j];
   if((p->segment==w.segment&&p->first<=w.last&&w.first<=p->last)||
      (p->base+bus(p->first)<w.base+bus((unsigned)w.last+1)&&
       w.base+bus(w.first)<p->base+bus((unsigned)p->last+1)))return 0;
  }
  out->windows[used++]=w;
 }
 out->count=used;return used!=0;
}
int pcie_mcfg_page(const struct pcie_mcfg *cfg,const struct pcie_target *device,uint64_t *page){
 if(!cfg||!device||!page||device->slot>31||device->function>7||cfg->count>PCIE_MCFG_MAX)return 0;
 unsigned matches=0;uint64_t at=0;
 for(unsigned i=0;i<cfg->count;i++){
  const struct pcie_mcfg_window *w=cfg->windows+i;
  if(!good_window(w))return 0;
  if(w->segment||device->bus<w->first||device->bus>w->last)continue;
  if(++matches>1)return 0;
  /* MCFG base corresponds to bus zero, not first_bus. */
  at=w->base+bus(device->bus)+((uint64_t)device->slot<<15)+((uint64_t)device->function<<12);
 }
 if(!matches)return 0;
 *page=at;return 1;
}

static int link_port(const struct pci_device *d,pci_read rd,void *ctx){
 if(!(rd(ctx,d->bus,d->slot,d->func,4)&(1u<<20)))return 0;
 uint64_t seen=0;
 unsigned at=rd(ctx,d->bus,d->slot,d->func,0x34)&255;
 unsigned matches=0;
 while(at){
  if(at<0x40||at>0xfc||(at&3)||(seen&(1ull<<(at>>2))))return 0;
  seen|=1ull<<(at>>2);
  uint32_t c=rd(ctx,d->bus,d->slot,d->func,(uint8_t)at);
  if(c==UINT32_MAX)return 0;
  if((c&255)==0x10){
   const unsigned type=(c>>20)&15;
   if(++matches!=1||(type!=4&&type!=6))return 0;
  }
  at=(c>>8)&255;
 }
 return matches==1;
}
int pcie_upstream(const struct pci_inventory *inv,unsigned child,pci_read rd,void *ctx,
                  struct pcie_target *out){
 if(!inv||!rd||!out||!child||child>255||inv->count!=inv->total||inv->count>PCI_MAX)return 0;
 unsigned matches=0;struct pcie_target candidate={0};
 for(unsigned i=0;i<inv->count;i++){
  const struct pci_device *d=inv->devices+i;
  if(d->baseclass!=6||d->subclass!=4||d->slot>31||d->func>7||d->bus>=child)continue;
  const uint32_t buses=rd(ctx,d->bus,d->slot,d->func,0x18);
  if((buses>>8&255)!=child)continue;
  if(++matches!=1||(buses&255)!=d->bus||(buses>>16&255)<child||
     (rd(ctx,d->bus,d->slot,d->func,0xc)>>16&0x7f)!=1||!link_port(d,rd,ctx))return 0;
  const uint32_t id=rd(ctx,d->bus,d->slot,d->func,0),cr=rd(ctx,d->bus,d->slot,d->func,8);
  if(id!=((uint32_t)d->device<<16|d->vendor)||(cr>>16)!=0x604)return 0;
  candidate=(struct pcie_target){id,cr,d->bus,d->slot,d->func};
 }
 if(matches!=1)return 0;
 *out=candidate;return 1;
}

int pcie_ecam_map(struct pcie_ecam_view *out,struct vm *vm,const struct pcie_mcfg *cfg,
                  const struct pcie_target *d,const void *map,size_t len,size_t stride){
 uint64_t at=0;
 if(!out)return 0;
 out->page=0;
 if(!vm||!vm->used||!map||!len||stride<40||len%stride||len/stride>8192||
    !pcie_mcfg_page(cfg,d,&at)||vm_lookup(vm,at,0,0))return 0;
 unsigned found=0;
 const uint8_t *m=map;
 for(size_t i=0;i<len;i+=stride){
  const uint64_t start=le(m+i+8,8),n=le(m+i+24,8);
  if(!n)continue;
  if((start&4095)||n>(UINT64_MAX-start)/4096)return 0;
  if(at>=start+n*4096||start>=at+4096)continue;
  /* Require firmware-reserved or explicit MMIO and reject overlapping,
     writable RAM, runtime pages, or a pre-existing allocator mapping. */
  const uint64_t type=le(m+i,4), attr=le(m+i+32,8);
  if(++found>1||(type!=0&&type!=11)||(attr&((1ULL<<63)|8u)))return 0;
 }
 if(!found||!vm_map_ro_uc_page(vm,at))return 0;
 *out=(struct pcie_ecam_view){vm,at,*d};
 return 1;
}

int pcie_ecam_read32(void *ctx,unsigned offset,uint32_t *out){
 const struct pcie_ecam_view *v=ctx;
 uint64_t pa=0,flags=0;
 if(!v||!v->page||!out||offset>0xffc||(offset&3)||
    !vm_lookup(v->vm,v->page+offset,&pa,&flags)||pa!=v->page+offset||
    (flags&(VM_W|VM_UC|VM_LARGE))!=VM_UC)return 0;
 *out=*(volatile const uint32_t*)(uintptr_t)pa;
 return *out!=UINT32_MAX;
}
int pcie_ecam_identity(const struct pcie_ecam_view *view){
 uint32_t a=0,b=0;
 return view&&pcie_ecam_read32((void*)view,0,&a)&&a==view->device.id&&
        pcie_ecam_read32((void*)view,8,&b)&&b==view->device.classrev;
}
