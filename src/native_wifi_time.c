#include "native_wifi_time.h"
static uint64_t le(const unsigned char*p,unsigned n){
 uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(i*8);return v;
}
void wifi_pm_fadt(struct wifi_pm*out,const unsigned char*d,size_t n){
 *out=(struct wifi_pm){0};
 /* Caller already verified the FADT signature, checksum, length and mapping. */
 if(!d||n<116||d[91]!=4)return;
 const uint32_t flags=(uint32_t)le(d+112,4);
 if(flags&(1u<<20))return; /* Hardware-reduced ACPI has no fixed PM timer. */
 uint64_t port=le(d+76,4);
 if(n>=220&&le(d+212,8)){
  if(d[208]!=1||(d[209]&&d[209]!=24&&d[209]!=32)||d[210]||(d[211]&&d[211]!=3))return;
  port=le(d+212,8);
 }
 if(port<0x400||port>0xfffc||(port&3)||(port>=0xcf8&&port<=0xcfc))return;
 out->port=(uint16_t)port;
 out->mask=(flags&(1u<<8))?UINT32_MAX:0x00ffffffu;
}
uint64_t wifi_ticks_for_us(uint64_t hz,unsigned us){
 if(!us||us>1000||hz<1000000||hz>10000000000ull)return 0;
 return (hz*us+999999)/1000000;
}
int wifi_wait_ticks(wifi_time_sample read,void*ctx,uint64_t mask,uint64_t requested,unsigned limit){
 if(!read||!requested||!limit||(mask!=0xffffffu&&mask!=UINT32_MAX&&mask!=UINT64_MAX)||
    requested>=mask/2)return 0;
 uint64_t first=0;
 if(!read(ctx,&first))return 0;
 uint64_t prior=0;
 for(unsigned t=0;t<limit;t++){
  uint64_t now=0;
  if(!read(ctx,&now))return 0;
  uint64_t delta=(now-first)&mask;
  if(delta>=mask/2||delta<prior)return 0; /* Inconsistent counter is not a delay. */
  if(delta>=requested)return 1;
  prior=delta;
 }
 return 0;
}
