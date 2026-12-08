#include "dmar_native_preflight.h"
static uint64_t le(const uint8_t*p,unsigned n){
 uint64_t x=0;for(unsigned i=0;i<n;i++)x|=(uint64_t)p[i]<<(i*8);return x;
}
static int ro_page(struct vm*v,uint64_t a){
 uint64_t*t=v->pool[0];
 for(int shift=39;shift>12;shift-=9){
  const uint64_t p=t[(a>>shift)&511];
  if(!(p&VM_P)||(p&VM_LARGE))return 0;
  t=(uint64_t*)(uintptr_t)(p&VM_ADDR);
 }
 uint64_t*p=&t[(a>>12)&511];
 if((*p&(VM_P|VM_UC))!=(VM_P|VM_UC)||(*p&VM_ADDR)!=a)return 0;
 *p&=~VM_W;
 __asm__ volatile("invlpg (%0)"::"r"((uintptr_t)a):"memory");
 return 1;
}
static int map_unit(const struct boot_info*b,struct vm*v,uint64_t a){
 const uint8_t*p=b->memory_map;
 if(!a||(a&4095)||a>=VM_LIMIT||!p||b->descriptor_size<40||
    !b->map_size||b->map_size%b->descriptor_size||b->map_size/b->descriptor_size>8192||
    vm_lookup(v,a,0,0))return 0;
 for(size_t i=0;i<b->map_size;i+=b->descriptor_size){
  uint64_t lo=le(p+i+8,8),pages=le(p+i+24,8);
  if(!pages)continue;
  if((lo&4095)||pages>(UINT64_MAX-lo)/4096)return 0;
  if(a<lo+4096*pages&&lo<a+4096&&(le(p+i,4)!=11||(le(p+i+32,8)&(1ULL<<63))))
   return 0;
 }
 return vm_map(v,a,4096,VM_UC)&&ro_page(v,a);
}
int dmar_native_read(void*ctx,uint64_t a,unsigned off,uint32_t*out){
 const struct dmar_native_probe*p=ctx;
 if(!p||!p->guard||!p->vm||!out||p->guard->units>DMAR_MAX_UNITS)return 0;
 if(off!=0&&off!=8&&off!=0x1c&&off!=0x64)return 0;
 unsigned known=0;
 for(unsigned i=0;i<p->guard->units;i++)if(p->guard->regs[i]==a)known=1;
 uint64_t phys=0,access=0;
 if(!known||!vm_lookup(p->vm,a+off,&phys,&access)||phys!=a+off||
    (access&(VM_W|VM_UC))!=VM_UC)return 0;
 *out=*(volatile const uint32_t*)(uintptr_t)(a+off);
 return *out!=UINT32_MAX;
}
enum dmar_identity dmar_native_prepare(const struct boot_info*b,struct vm*v,int own_paging,
                                      struct dmar_native_probe*out){
 if(!out)return DMAR_UNKNOWN;
 *out=(struct dmar_native_probe){0};
 if(!b||!v||!b->acpi.wlan_dmar.valid||!b->acpi.wlan_dmar.units||
    b->acpi.wlan_dmar.units>DMAR_MAX_UNITS)return DMAR_UNKNOWN;
 const struct dmar_guard*d=&b->acpi.wlan_dmar;
 if(d->require_translation)return DMAR_POLICY;
 if(!own_paging)return DMAR_UNKNOWN;
 for(unsigned i=0;i<d->units;i++)if(!map_unit(b,v,d->regs[i]))return DMAR_UNKNOWN;
 out->vm=v;
 out->guard=d;
 return dmar_guard_identity(d,dmar_native_read,out);
}
void dmar_native_preflight(const struct boot_info*b,struct vm*v,const struct pci_inventory*inv,
                           pci_read pci,int config_ok,int own_paging,struct dmar_preflight_report*out){
 *out=(struct dmar_preflight_report){0};
 out->pci=config_ok?iwl_native_validate(&b->wlan,inv,pci,0):IWL_NATIVE_CONFIG_UNAVAILABLE;
 out->bar=out->pci==IWL_NATIVE_WINDOW_READY&&b->wlan.length>=8192;
 const struct dmar_guard*d=&b->acpi.wlan_dmar;
 if(!d->valid||d->units>DMAR_MAX_UNITS)return;
 out->units=d->units;
 struct dmar_native_probe p;
 out->dma=dmar_native_prepare(b,v,own_paging,&p);
}
void dmar_preflight_text(const struct dmar_preflight_report*s,char out[DMAR_REPORT_LEN]){
 static const char fmt[]="VORA-DMA1 T=13 P=00 D=00 N=00 B=00";
 _Static_assert(sizeof fmt==DMAR_REPORT_LEN,"DMA report size");
 for(size_t i=0;i<sizeof fmt;i++)out[i]=fmt[i];
 out[17]=(char)('0'+s->pci/10);out[18]=(char)('0'+s->pci%10);
 out[23]=(char)('0'+s->dma);out[28]=(char)('0'+s->units);out[33]=(char)('0'+s->bar);
}
