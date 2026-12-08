#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_format.h"
int main(void){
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
 for(unsigned i=0;i<10000;i++){for(unsigned j=0;j<sizeof data;j++){seed=seed*1664525u+1013904223u;data[j]=(unsigned char)(seed>>24);}size_t n=seed%sizeof data;enum app_format f=app_identify_header(data,n);assert(f>=APP_UNKNOWN&&f<=APP_PE64_X86_64_HEADER);}
 puts("PASS: ELF64 and PE32+ header recognition, truncation, unsupported machine/encoding, invalid offsets and randomized input.");
}
