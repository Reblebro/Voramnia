#include "file_manager.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define N 32768u
static unsigned char disk[N][VA_BLOCK];
static va_fs fs,restored;
static int rd(void*c,uint64_t n,void*p){(void)c;if(n>=N)return 0;memcpy(p,disk[n],512);return 1;}
static int wr(void*c,uint64_t n,const void*p){(void)c;if(!n||n>=N)return 0;memcpy(disk[n],p,512);return 1;}
static int fl(void*c){(void)c;return 1;}
static int src(void*c,uint64_t n,void*p,unsigned count){(void)c;unsigned char*b=p;for(unsigned i=0;i<count;i++)b[i]=(unsigned char)(n+i);return 1;}
int main(void){
 va_io io={0,N,rd,wr,fl};va_header(disk[0],N);assert(va_mount(&fs,&io));
 assert(va_begin(&fs));unsigned big=va_create(&fs,0,"LARGE.BIN",VA_FILE);assert(big&&va_replace(&fs,big,5u*1024u*1024u+7,src,0)&&va_commit(&fs));
 file_manager f;fm_init(&f);fm_bind_amalgam(&f,&fs);fm_toggle(&f);
 fm_entry e;assert(fm_info(&f,big,&e)&&e.length==5u*1024u*1024u+7);
 fm_key(&f,FM_ENTER);assert(f.mode==FM_LIST&&f.status==5&&!fm_dirty(&f));
 assert(va_verify(&fs,big));
 fm_key(&f,FM_FOLDER);fm_char(&f,'D');fm_char(&f,'\n');assert(fm_children(&f,0)==2);
 fm_key(&f,FM_DOWN);fm_key(&f,FM_ENTER);assert(f.parent==2);
 fm_key(&f,FM_NEW);fm_char(&f,'A');fm_char(&f,'\n');fm_key(&f,FM_ENTER);assert(f.mode==FM_EDIT);
 fm_char(&f,'X');fm_char(&f,'Y');fm_key(&f,FM_SAVE);assert(f.save_pending&&fm_dirty(&f));assert(fm_commit_amalgam(&f)&&!fm_dirty(&f));
 assert(va_mount(&restored,&io)&&va_verify(&restored,big));
 unsigned file=va_find(&restored,2,"A");unsigned char data[2];assert(file&&va_read(&restored,file,0,data,2)&&!memcmp(data,"XY",2));
 fm_bind_amalgam(&f,&restored);fm_key(&f,FM_DOWN);fm_key(&f,FM_ENTER);fm_key(&f,FM_ENTER);assert(f.mode==FM_EDIT&&f.length==2&&!memcmp(f.input,"XY",2));
 fm_char(&f,'Z');fm_key(&f,FM_BACK);assert(f.mode==FM_DISCARD);fm_key(&f,FM_ENTER);assert(f.mode==FM_LIST&&!fm_dirty(&f));assert(va_verify(&restored,file));
 puts("PASS: Files manager lists >5MiB, refuses unsafe editing, creates and persists nested text on Amalgamation, cold reopen, discard protection");
}
