#include "native_wifi_timer.h"
#include "io.h"
static void cpuid(uint32_t leaf,uint32_t*r){
 __asm__ volatile("cpuid":"=a"(r[0]),"=b"(r[1]),"=c"(r[2]),"=d"(r[3]):"a"(leaf),"c"(0));
}
static uint64_t exact_tsc_hz(void){
 uint32_t r[4];
 cpuid(0,r);
 if(r[0]<0x15||r[1]!=0x756e6547||r[3]!=0x49656e69||r[2]!=0x6c65746e)return 0;
 cpuid(1,r);if(!(r[3]&(1u<<4))||!(r[3]&(1u<<26)))return 0; /* RDTSC and LFENCE. */
 cpuid(0x80000000u,r);if(r[0]<0x80000007u)return 0;
 cpuid(0x80000007u,r);if(!(r[3]&(1u<<8)))return 0;
 cpuid(0x15,r);
 if(!r[0]||!r[1]||!r[2])return 0; /* No assumed frequency from model or boost. */
 uint64_t hz=((uint64_t)r[2]*r[1]+r[0]-1)/r[0];
 return hz>=100000000&&hz<=10000000000ull?hz:0;
}
static int tick(void*ctx,uint64_t*out){
 const struct native_wifi_timer*c=ctx;
 __asm__ volatile("pause":::"memory");
 if(c->kind==WIFI_TIME_PM){
  const uint32_t raw=inl(c->pm.port);
  if(raw==UINT32_MAX)return 0;
  *out=raw&c->pm.mask;return 1;
 }
 if(c->kind==WIFI_TIME_TSC){
  uint32_t lo,hi;
  __asm__ volatile("lfence; rdtsc; lfence":"=a"(lo),"=d"(hi)::"memory");
  *out=((uint64_t)hi<<32)|lo;return 1;
 }
 return 0;
}
int native_wifi_delay(struct native_wifi_timer*c,unsigned us){
 if(!c||!c->kind||!us||us>25000)return 0;
 while(us){
  unsigned at=us>100?100:us;
  if(!wifi_wait_ticks(tick,c,c->mask,wifi_ticks_for_us(c->hz,at),100000))return 0;
  us-=at;
 }
 return 1;
}
void native_wifi_timer_init(struct native_wifi_timer*c,struct wifi_pm pm){
 *c=(struct native_wifi_timer){.pm=pm};
 uint64_t hz=exact_tsc_hz();
 if(hz){
  c->kind=WIFI_TIME_TSC;c->hz=hz;c->mask=UINT64_MAX;
  if(native_wifi_delay(c,2))return;
 }
 if(c->pm.port){
  c->kind=WIFI_TIME_PM;c->hz=3579545;c->mask=c->pm.mask;
  if(native_wifi_delay(c,2))return;
 }
 c->kind=WIFI_TIME_NONE;
}


int native_wifi_deadline_begin(struct native_wifi_timer*c,struct wifi_deadline*d,unsigned us){
 return c&&c->kind&&wifi_deadline_begin(d,tick,c,c->mask,c->hz,us);
}
int native_wifi_deadline_poll(struct native_wifi_timer*c,struct wifi_deadline*d){
 return c&&c->kind?wifi_deadline_poll(d,tick,c):-1;
}
