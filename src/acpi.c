#include "acpi.h"
static uint32_t u32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t u64(const unsigned char*p){return u32(p)|(uint64_t)u32(p+4)<<32;}
static int eq(const unsigned char*p,const char*s,unsigned n){for(unsigned i=0;i<n;i++)if(p[i]!=(unsigned char)s[i])return 0;return 1;}
static int sum(const unsigned char*p,size_t n){unsigned char x=0;for(size_t i=0;i<n;i++)x+=p[i];return x==0;}
static const unsigned char* table(acpi_resolve r,void*c,uint64_t a,const char*sig,uint32_t*len){const unsigned char*p=r(c,a,36);if(!p||!eq(p,sig,4))return 0;*len=u32(p+4);if(*len<36||*len>1048576)return 0;p=r(c,a,*len);return p&&sum(p,*len)?p:0;}
static void madt(struct acpi_info*i,const unsigned char*d,uint32_t n){if(n<44)return;unsigned count=0;for(uint32_t o=44;o<n;){if(n-o<2||d[o+1]<2||d[o+1]>n-o)return;unsigned z=d[o+1];if(d[o]==1){if(z<12||count==MAX_IOAPIC)return;uint64_t a=u32(d+o+4);if(!a||(a&4095))return;for(unsigned j=0;j<count;j++)if(i->ioapic[j]==a)return;i->ioapic[count++]=a;}o+=z;}i->ioapic_count=count;i->has_pic=u32(d+40)&1;i->madt_valid=1;}
void acpi_probe(struct acpi_info*i,uint64_t addr,acpi_resolve r,void*c){i->rsdp_valid=i->fadt_valid=i->has_8042=i->legacy_devices=i->madt_valid=i->has_pic=i->ioapic_count=0;
#ifdef VORAMNIA_NATIVE_8265_TRIAL
 i->wlan_pm=(struct wifi_pm){0};
 unsigned wifi_fadt_seen=0;
#endif
 #ifdef VORAMNIA_8265_DMA_PREFLIGHT
 i->wlan_dmar.valid=i->wlan_dmar.units=i->wlan_dmar.regions=i->wlan_dmar.require_translation=0;
 unsigned dmar_seen=0;
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
 i->wlan_mcfg.count=0;
 unsigned mcfg_seen=0;
#endif
 const unsigned char*p=r(c,addr,20);if(!p||!eq(p,"RSD PTR ",8)||!sum(p,20))return;uint64_t root=u32(p+16);unsigned stride=4;if(p[15]>=2){p=r(c,addr,36);if(!p)return;uint32_t n=u32(p+20);if(n<36||n>4096)return;p=r(c,addr,n);if(!p||!sum(p,n))return;uint64_t x=u64(p+24);if(x){root=x;stride=8;}}i->rsdp_valid=1;uint32_t len;const unsigned char*t=table(r,c,root,stride==8?"XSDT":"RSDT",&len);if(!t||(len-36)%stride)return;for(uint32_t o=36;o<len;o+=stride){uint64_t a=stride==8?u64(t+o):u32(t+o);uint32_t f;const unsigned char*d=table(r,c,a,"FACP",&f);if(d&&f>=111&&d[8]>=2){i->fadt_valid=1;i->legacy_devices=!!(d[109]&1);i->has_8042=!!(d[109]&2);
#ifdef VORAMNIA_NATIVE_8265_TRIAL
 if(!wifi_fadt_seen++)wifi_pm_fadt(&i->wlan_pm,d,f);
 else i->wlan_pm=(struct wifi_pm){0};
#endif
 }d=table(r,c,a,"APIC",&f);if(d&&!i->madt_valid)madt(i,d,f);
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
 d=table(r,c,a,"DMAR",&f);
 if(d){
  if(dmar_seen++)i->wlan_dmar.valid=0;
  else dmar_guard_parse(&i->wlan_dmar,d,f);
 }
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
 d=table(r,c,a,"MCFG",&f);
 if(d){
  if(mcfg_seen++)i->wlan_mcfg.count=0;
  else pcie_mcfg_parse(&i->wlan_mcfg,d,f);
 }
#endif
 }}
