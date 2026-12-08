#include "dmar_guard.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t raw[112];
static unsigned reads,active,changing,protected;
static void put(unsigned i,unsigned w,uint64_t v){
 for(unsigned b=0;b<w;b++)raw[i+b]=(uint8_t)(v>>(8*b));
}
static void checksum(void){
 raw[9]=0;
 for(unsigned i=0;i<sizeof raw;i++)if(i!=9)raw[9]-=raw[i];
}
static void fixture(void){
 memset(raw,0,sizeof raw);memcpy(raw,"DMAR",4);put(4,4,sizeof raw);
 raw[8]=1;raw[36]=38;put(50,2,16);raw[52]=1;put(56,8,0xfed90000);
 put(66,2,16);put(72,8,0xfed91000); /* Second engine has local scopes. */
 put(80,2,1);put(82,2,32);put(88,8,0x17ff0000);put(96,8,0x17ffffff);
 raw[104]=1;raw[105]=8;raw[110]=3;
 checksum();reads=active=changing=protected=0;
}
static int read(void*unused,uint64_t base,unsigned offset,uint32_t*out){
 (void)unused;assert(base==0xfed90000||base==0xfed91000);
 assert(!offset||offset==8||offset==0x1c||offset==0x64);
 reads++;
 *out=offset==0?0x10:offset==8?(protected?1u<<5:0):offset==0x64?1u:
       (active&&base==0xfed91000)||(changing&&reads==4)?1u<<31:0;
 return 1;
}
int main(void){
 struct dmar_guard g;
 assert(!dmar_guard_parse(&g,0,0)&&dmar_guard_identity(&g,read,0)==DMAR_UNKNOWN);
 fixture();assert(dmar_guard_parse(&g,raw,sizeof raw));
 assert(g.units==2&&g.regions==1&&dmar_guard_identity(&g,read,0)==DMAR_IDENTITY&&reads==8);
 active=1;assert(dmar_guard_identity(&g,read,0)==DMAR_ACTIVE);
 reads=active=0;changing=1;assert(dmar_guard_identity(&g,read,0)==DMAR_UNKNOWN);
 changing=0;protected=1;assert(dmar_guard_identity(&g,read,0)==DMAR_ACTIVE);
 uint64_t next=0;
 assert(dmar_guard_exclusion(&g,0x17fe0000,0x30000,&next)==1&&next==0x18000000);
 assert(dmar_guard_exclusion(&g,0x18000000,4096,&next)==0&&next==0x18000000);
 assert(dmar_guard_exclusion(&g,UINT64_MAX-1,4,&next)<0);
 fixture();raw[37]=4;checksum();assert(dmar_guard_parse(&g,raw,sizeof raw));
 assert(dmar_guard_identity(&g,read,0)==DMAR_POLICY&&!reads);
 fixture();raw[52]=0;checksum();assert(dmar_guard_parse(&g,raw,sizeof raw));
 assert(dmar_guard_identity(&g,read,0)==DMAR_PARTIAL&&reads==8);
 fixture();put(72,8,0xfed90000);checksum();assert(!dmar_guard_parse(&g,raw,sizeof raw));
 fixture();raw[105]=7;checksum();assert(!dmar_guard_parse(&g,raw,sizeof raw));
 fixture();put(96,8,0x17ff0000);checksum();assert(!dmar_guard_parse(&g,raw,sizeof raw));
 fixture();raw[82]=0;checksum();assert(!dmar_guard_parse(&g,raw,sizeof raw));
 fixture();raw[6]^=1;assert(!dmar_guard_parse(&g,raw,sizeof raw));
 puts("PASS: validated DMAR bounds, reserved ranges, coverage, and read-only translation refusal");
}
