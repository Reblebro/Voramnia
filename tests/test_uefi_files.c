#include "uefi_files.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
/* Stub protocol has the real ABI layout. No hardware or firmware involved. */
struct efi_file {
 uint64_t revision;status(*open)(struct efi_file*,struct efi_file**,const uint16_t*,uint64_t,uint64_t);
 status(*close)(struct efi_file*);void*delete;status(*read)(struct efi_file*,size_t*,void*);
 status(*write)(struct efi_file*,size_t*,const void*);void*get_position;status(*set_position)(struct efi_file*,uint64_t);void*get_info,*set_info;status(*flush)(struct efi_file*);
};
static unsigned char bytes[VF_VOLUME_BLOCKS*VF_BLOCK];static size_t pos,limit=sizeof bytes;static unsigned writes,closes,fail_write;
static status close_file(struct efi_file*f){(void)f;closes++;return 0;}
static status read_file(struct efi_file*f,size_t*n,void*p){(void)f;if(pos>limit)return 1;if(*n>limit-pos)*n=limit-pos;memcpy(p,bytes+pos,*n);pos+=*n;return 0;}
static status write_file(struct efi_file*f,size_t*n,const void*p){(void)f;if(fail_write||pos>limit||*n>limit-pos)return 1;memcpy(bytes+pos,p,*n);pos+=*n;writes++;return 0;}
static status seek(struct efi_file*f,uint64_t p){(void)f;if(p>limit)return 1;pos=(size_t)p;return 0;}
static status flush(struct efi_file*f){(void)f;return 0;}
static struct efi_file file={.close=close_file,.read=read_file,.write=write_file,.set_position=seek,.flush=flush};
static status open_file(struct efi_file*f,struct efi_file**p,const uint16_t*n,uint64_t mode,uint64_t attr){(void)f;assert(mode==3&&!attr&&n[0]==92&&n[1]=='V');*p=&file;return 0;}
static struct efi_file root={.open=open_file,.close=close_file};
static status get_root(void*f,struct efi_file**p){(void)f;*p=&root;return 0;}
static struct {uint64_t revision;status(*root)(void*,struct efi_file**);} fs={1,get_root};
static struct {uint32_t revision;handle parent;struct system_table*s;handle device;} loaded={.device=(void*)2};
static status get(handle h,const struct guid*g,void**p){(void)g;if(h==(void*)1)*p=&loaded;else if(h==(void*)2)*p=&fs;else return 1;return 0;}
static vf_store store,scratch;
int main(void){
 struct boot_services boot={0};boot.fn[16]=(void*)get;struct system_table sys={.boot=&boot};efi_files f;vf_io io;
 assert(!efi_files_open(&f,(void*)1,&sys,&io)&&!writes);
 vf_format_header(bytes);assert(efi_files_open(&f,(void*)1,&sys,&io));
 assert(!io.write(io.ctx,0,bytes)&&!io.write(io.ctx,VF_VOLUME_BLOCKS,bytes)&&!writes);
 assert(vf_mount(&store,&scratch,&io)==1);
 unsigned id=vf_create(&store,0,"TEST.TXT",VF_FILE);assert(id&&vf_write(&store,id,"abc",3)&&vf_save(&store,&scratch,&io));
 assert(efi_files_close(&f)&&writes);
 assert(efi_files_open(&f,(void*)1,&sys,&io)&&vf_mount(&store,&scratch,&io)==1&&store.e[0].length==3&&!memcmp(store.e[0].data,"abc",3));
 fail_write=1;assert(!io.write(io.ctx,1,bytes)&&!io.read(io.ctx,1,bytes)&&f.fault);assert(efi_files_close(&f));
 limit--;assert(!efi_files_open(&f,(void*)1,&sys,&io));limit++;
 loaded.device=0;assert(!efi_files_open(&f,(void*)1,&sys,&io));
 puts("PASS: explicit boot volume, verified container, bounded writes, cold reopen and I/O failure latch");
}
