#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_format.h"
static void put(unsigned char*p,uint32_t x,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(x>>(8*i));}
static size_t zip_marker(unsigned char*p,const char*name){
 size_t k=strlen(name),c=30+k,e=c+46+k;
 memset(p,0,e+22);
 put(p,0x04034b50u,4);put(p+26,(uint32_t)k,2);memcpy(p+30,name,k);
 put(p+c,0x02014b50u,4);put(p+c+28,(uint32_t)k,2);memcpy(p+c+46,name,k);
 put(p+e,0x06054b50u,4);put(p+e+8,1,2);put(p+e+10,1,2);
 put(p+e+12,(uint32_t)(e-c),4);put(p+e+16,(uint32_t)c,4);
 return e+22;
}
static void mobile_test(void){
 unsigned char p[256];
 size_t n=zip_marker(p,"AndroidManifest.xml");
 assert(app_identify_mobile_package(p,n)==MOBILE_APK_CANDIDATE);
 for(size_t i=0;i<n;i++)assert(app_identify_mobile_package(p,i)==MOBILE_UNKNOWN);
 p[30]='X';assert(app_identify_mobile_package(p,n)==MOBILE_UNKNOWN);
 n=zip_marker(p,"Payload/Test.app/Info.plist");
 assert(app_identify_mobile_package(p,n)==MOBILE_IPA_CANDIDATE);
 for(size_t i=0;i<n;i++)assert(app_identify_mobile_package(p,i)==MOBILE_UNKNOWN);
 p[n-6]=0xff;assert(app_identify_mobile_package(p,n)==MOBILE_UNKNOWN);
 n=zip_marker(p,"Other/Info.plist");assert(app_identify_mobile_package(p,n)==MOBILE_UNKNOWN);
 n=zip_marker(p,"Payload/.app/Info.plist");assert(app_identify_mobile_package(p,n)==MOBILE_UNKNOWN);
 n=zip_marker(p,"Payload/Test.app/Info.plist");p[n-18]=1;assert(app_identify_mobile_package(p,n)==MOBILE_UNKNOWN);
 assert(app_identify_mobile_package(0,0)==MOBILE_UNKNOWN);
 puts("PASS: classic ZIP mobile package markers, truncation, mismatched names, unsupported archive and invalid offsets.");
}
int main(void){mobile_test();
 unsigned char elf[64]={0x7f,'E','L','F',2,1,1};elf[16]=2;elf[18]=62;elf[20]=1;elf[52]=64;
 assert(app_identify_header(elf,sizeof elf)==APP_ELF64_X86_64_HEADER);
 for(size_t n=0;n<sizeof elf;n++)assert(app_identify_header(elf,n)==APP_UNKNOWN);
 elf[18]=3;assert(app_identify_header(elf,sizeof elf)==APP_UNKNOWN);elf[18]=62;elf[5]=2;assert(app_identify_header(elf,sizeof elf)==APP_UNKNOWN);
 unsigned char pe[240]={0};pe[0]='M';pe[1]='Z';pe[60]=64;pe[64]='P';pe[65]='E';pe[68]=0x64;pe[69]=0x86;pe[70]=1;pe[84]=112;pe[86]=2;pe[88]=0x0b;pe[89]=2;
 assert(app_identify_header(pe,sizeof pe)==APP_PE64_X86_64_HEADER);
 for(size_t n=0;n<sizeof pe;n++)assert(app_identify_header(pe,n)==APP_UNKNOWN);
 pe[63]=0xff;assert(app_identify_header(pe,sizeof pe)==APP_UNKNOWN);pe[63]=0;pe[84]=1;assert(app_identify_header(pe,sizeof pe)==APP_UNKNOWN);
 assert(app_identify_header(0,240)==APP_UNKNOWN);
 unsigned char data[256];uint32_t seed=17;
 for(unsigned i=0;i<10000;i++){for(unsigned j=0;j<sizeof data;j++){seed=seed*1664525u+1013904223u;data[j]=(unsigned char)(seed>>24);}size_t n=seed%sizeof data;enum app_format f=app_identify_header(data,n);assert(f>=APP_UNKNOWN&&f<=APP_PE64_X86_64_HEADER);enum mobile_package m=app_identify_mobile_package(data,n);assert(m>=MOBILE_UNKNOWN&&m<=MOBILE_IPA_CANDIDATE);}
 puts("PASS: ELF64 and PE32+ header recognition, truncation, unsupported machine/encoding, invalid offsets and randomized input.");
}
