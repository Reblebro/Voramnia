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
 fm_key(&f,FM_BACK);assert(f.parent==0);fm_key(&f,FM_UP);assert(f.selected==0);
 fm_key(&f,FM_COPY);assert(fm_clipboard_mode(&f)==1);
 fm_key(&f,FM_DOWN);fm_key(&f,FM_ENTER);assert(f.parent==2);fm_key(&f,FM_PASTE);assert(f.mode==FM_PASTE_NAME);
 fm_char(&f,'2');fm_char(&f,'\n');assert(f.mode==FM_LIST&&fm_dirty(&f));assert(fm_commit_amalgam(&f));
 unsigned copy_id=va_find(&restored,2,"LARGE.BIN2");assert(copy_id&&va_verify(&restored,copy_id)&&restored.live.node[copy_id-1].length==5u*1024u*1024u+7);
 fm_key(&f,FM_DOWN);assert(f.selected==1);fm_key(&f,FM_CUT);assert(fm_clipboard_mode(&f)==2);fm_key(&f,FM_BACK);fm_key(&f,FM_PASTE);assert(f.mode==FM_PASTE_NAME);fm_char(&f,'\n');assert(fm_commit_amalgam(&f));
 assert(va_find(&restored,0,"LARGE.BIN2")==copy_id&&!va_find(&restored,2,"LARGE.BIN2")&&va_verify(&restored,copy_id));
 assert(va_mount(&fs,&io)&&va_verify(&fs,big)&&va_verify(&fs,copy_id));
 uint64_t bad=fs.live.node[big-1].extent[0].start;disk[bad][0]^=1;assert(va_begin(&fs)&&!va_clone(&fs,big,0,"CORRUPT.BIN")&&!va_find(&fs,0,"CORRUPT.BIN"));va_abort(&fs);disk[bad][0]^=1;
 puts("PASS: >5MiB listing and guard, nested text persistence, streamed copy, cut/move, corruption rejection and cold reopen");
}
