#include "files.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static vf_store s,t,restored;
static unsigned char disk[VF_VOLUME_BLOCKS][512];
static int fail_at=-1,tear;
static int rd(void*c,unsigned n,void*p){(void)c;if(n>=VF_VOLUME_BLOCKS)return 0;memcpy(p,disk[n],512);return 1;}
static int wr(void*c,unsigned n,const void*p){(void)c;if(n==0||n>=VF_VOLUME_BLOCKS)return 0;if((int)n==fail_at){if(tear)memcpy(disk[n],p,127);return 0;}memcpy(disk[n],p,512);return 1;}
static int fl(void*c){(void)c;return 1;}
int main(void){
 vf_io io={0,rd,wr,fl};assert(vf_mount(&s,&t,&io)<0&&!s.mounted);
 vf_format_header(disk[0]);assert(vf_mount(&s,&t,&io)==1&&s.mounted);
 unsigned folder=vf_create(&s,0,"DOCUMENTS",VF_DIRECTORY);assert(folder);
 unsigned file=vf_create(&s,folder,"HELLO.TXT",VF_FILE);assert(file);
 unsigned char bytes[VF_BYTES];for(unsigned i=0;i<VF_BYTES;i++)bytes[i]=(unsigned char)i;
 assert(vf_write(&s,file,bytes,VF_BYTES));assert(!vf_remove(&s,folder));assert(!vf_create(&s,folder,"HELLO.TXT",VF_FILE));assert(!vf_rename(&s,file,"../bad"));
 assert(vf_save(&s,&t,&io)&&s.generation==1&&!s.dirty);
 assert(vf_mount(&restored,&t,&io)==1&&restored.generation==1&&restored.e[file-1].length==VF_BYTES&&!memcmp(restored.e[file-1].data,bytes,VF_BYTES));
 assert(vf_rename(&s,file,"RENAMED.BIN"));assert(vf_save(&s,&t,&io)&&s.generation==2);
 assert(vf_mount(&restored,&t,&io)==1&&vf_find(&restored,folder,"RENAMED.BIN")==file);
 assert(vf_write(&s,file,"new",3));fail_at=1;tear=1;assert(!vf_save(&s,&t,&io)&&s.error);
 fail_at=-1;assert(vf_mount(&restored,&t,&io)==1&&restored.generation==2&&restored.e[file-1].length==VF_BYTES);
 assert(vf_remove(&restored,file)&&vf_remove(&restored,folder));assert(vf_save(&restored,&t,&io));assert(vf_mount(&s,&t,&io)==1&&!vf_children(&s,0));
 puts("PASS: native file bytes, folders, rename, duplicate rejection, explicit deletion, cold mount and torn commit recovery");
}
