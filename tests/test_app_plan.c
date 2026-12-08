#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_plan.h"
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static void segment(unsigned char*p,uint64_t offset,uint64_t va,unsigned flags){
 put(p,1,4);put(p+4,flags,4);put(p+8,offset,8);put(p+16,va,8);
 put(p+32,16,8);put(p+40,32,8);put(p+48,4096,8);
}
static void fixture(unsigned char*p){
 memset(p,0,8192);p[0]=0x7f;p[1]='E';p[2]='L';p[3]='F';p[4]=2;p[5]=1;p[6]=1;
 put(p+16,2,2);put(p+18,62,2);put(p+20,1,4);put(p+24,0x400100,8);
 put(p+32,64,8);put(p+52,64,2);put(p+54,56,2);put(p+56,2,2);
 segment(p+64,256,0x400100,5);segment(p+120,4096,0x401000,6);
}
int main(void){
 unsigned char p[8192];struct app_load_plan plan;
 fixture(p);assert(app_destination_for(p,sizeof p)==DEST_LINUX);
 assert(app_plan_static_elf(p,sizeof p,&plan)&&plan.count==2&&plan.entry==0x400100);
 assert(plan.segments[1].memory_size==32&&plan.segments[1].file_size==16);
 for(size_t n=0;n<4112;n++)assert(!app_plan_static_elf(p,n,&plan)&&!plan.count);
 fixture(p);put(p+68,7,4);assert(!app_plan_static_elf(p,sizeof p,&plan)&&!plan.count);
 fixture(p);put(p+24,0x401000,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+24,0x400110,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+136,0x400000,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+120,3,4);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+120,7,4);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+160,0xffffffffffffffffULL,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+128,8192,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+32,0xffffffffffffffffULL,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+16,3,2);assert(!app_plan_static_elf(p,sizeof p,&plan));
 fixture(p);put(p+160,512ULL*1024*1024,8);assert(!app_plan_static_elf(p,sizeof p,&plan));
 assert(app_destination_for(0,0)==DEST_UNKNOWN&&!app_plan_static_elf(0,0,&plan));
 unsigned char pe[240]={0};pe[0]='M';pe[1]='Z';pe[60]=64;pe[64]='P';pe[65]='E';pe[68]=0x64;pe[69]=0x86;pe[70]=1;pe[84]=112;pe[86]=2;pe[88]=0x0b;pe[89]=2;
 assert(app_destination_for(pe,sizeof pe)==DEST_WINDOWS);
 puts("PASS: static ELF load-plan preflight, zero-fill metadata, entry checks, page overlap, unsupported linking, bounds and destination selection.");
}
