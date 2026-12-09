#include "native_wifi_time.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned char fadt[220];
static void set(unsigned offset,unsigned n,uint64_t v){
 for(unsigned i=0;i<n;i++)fadt[offset+i]=(uint8_t)(v>>(8*i));
}
struct pattern {const uint64_t*seq;unsigned n,at;};
static int sample(void*ctx,uint64_t*v){
 struct pattern*p=ctx;
 if(p->at>=p->n)return 0;
 *v=p->seq[p->at++];return 1;
}
int main(void){
 struct wifi_pm pm;
 memset(fadt,0,sizeof fadt);fadt[91]=4;
 set(76,4,0x1808);
 wifi_pm_fadt(&pm,fadt,sizeof fadt);
 assert(pm.port==0x1808&&pm.mask==0xffffffu);
 set(112,4,1<<8);
 wifi_pm_fadt(&pm,fadt,sizeof fadt);assert(pm.mask==UINT32_MAX);
 fadt[208]=1;fadt[209]=32;fadt[211]=3;set(212,8,0x4008);
 wifi_pm_fadt(&pm,fadt,sizeof fadt);assert(pm.port==0x4008);
 fadt[208]=0;wifi_pm_fadt(&pm,fadt,sizeof fadt);assert(!pm.port);
 wifi_pm_fadt(&pm,fadt,116);assert(pm.port==0x1808);
 fadt[208]=1;set(212,8,0xcf8);wifi_pm_fadt(&pm,fadt,sizeof fadt);assert(!pm.port);
 set(212,8,0x4001);wifi_pm_fadt(&pm,fadt,sizeof fadt);assert(!pm.port);
 set(112,4,1<<20);wifi_pm_fadt(&pm,fadt,116);assert(!pm.port);
 assert(wifi_ticks_for_us(3579545,2)==8&&wifi_ticks_for_us(3579545,100)==358);
 assert(wifi_ticks_for_us(1900000000,100)==190000&&!wifi_ticks_for_us(UINT64_MAX,100));
 const uint64_t wrap[]={0xfffffe,0xffffff,0,1};
 struct pattern a={wrap,4,0};
 assert(wifi_wait_ticks(sample,&a,0xffffff,3,3));
 const uint64_t retro[]={100,101,100,106};
 a=(struct pattern){retro,4,0};
 assert(!wifi_wait_ticks(sample,&a,UINT32_MAX,6,3));
 const uint64_t frozen[]={100,100,100,100};
 a=(struct pattern){frozen,4,0};
 assert(!wifi_wait_ticks(sample,&a,UINT64_MAX,3,2)&&a.at==3);
 struct wifi_deadline d;
 uint64_t seconds[17];
 const uint64_t rate=3579545,mask=0xffffffu,start=mask-67;
 for(unsigned t=0;t<17;t++)seconds[t]=(start+t*rate)&mask;
 a=(struct pattern){seconds,17,0};
 assert(wifi_deadline_begin(&d,sample,&a,mask,rate,15000000));
 for(unsigned t=1;t<15;t++)assert(wifi_deadline_poll(&d,sample,&a)==1);
 assert(wifi_deadline_poll(&d,sample,&a)==0&&a.at==16);
 assert(wifi_deadline_poll(&d,sample,&a)==0&&a.at==16); /* sticky expiry, >3 wraps */
 a=(struct pattern){seconds,17,0};
 assert(wifi_deadline_begin(&d,sample,&a,mask,rate,5000000));
 for(unsigned t=1;t<5;t++)assert(wifi_deadline_poll(&d,sample,&a)==1);
 assert(wifi_deadline_poll(&d,sample,&a)==0);
 a=(struct pattern){retro,4,0};
 assert(wifi_deadline_begin(&d,sample,&a,UINT64_MAX,1000000000,2000000));
 assert(wifi_deadline_poll(&d,sample,&a)==1&&wifi_deadline_poll(&d,sample,&a)==-1);
 assert(wifi_deadline_poll(&d,sample,&a)==-1&&a.at==3);
 a=(struct pattern){wrap,1,0};
 assert(wifi_deadline_begin(&d,sample,&a,mask,rate,1000));
 assert(wifi_deadline_poll(&d,sample,&a)==-1);
 assert(!wifi_deadline_begin(&d,sample,&a,mask,rate,15000001));
 puts("PASS: bounded native timer, FADT whitelist, multi-wrap deadlines, sticky expiry and regression rejection");
}
