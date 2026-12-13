#include "amalgam.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define N 16384u
static unsigned char disk[N][VA_BLOCK];
static va_fs fs,restored;
static uint64_t reads,writes;static int fail_header;
static int rd(void*c,uint64_t a,void*p){(void)c;if(a>=N)return 0;reads++;memcpy(p,disk[a],VA_BLOCK);return 1;}
static int wr(void*c,uint64_t a,const void*p){(void)c;if(!a||a>=N)return 0;writes++;if(fail_header&&a<VA_DATA_START&&!memcmp(p,"VORAAMTX",8)){memcpy(disk[a],p,16);return 0;}memcpy(disk[a],p,VA_BLOCK);return 1;}
static int fl(void*c){(void)c;return 1;}
static int source(void*c,uint64_t offset,void*p,unsigned n){unsigned char*b=p;unsigned seed=*(unsigned*)c;for(unsigned i=0;i<n;i++)b[i]=(unsigned char)((offset+i)*17+seed);return 1;}
int main(void){
 va_io io={0,N,rd,wr,fl};assert(!va_mount(&fs,&io)&&!writes);
 va_header(disk[0],N);assert(va_mount(&fs,&io)&&va_begin(&fs));
 unsigned dir=va_create(&fs,0,"GAMES",VA_DIR),id=va_create(&fs,dir,"DATA.BIN",VA_FILE),seed=9;assert(dir&&id);
 assert(!va_move(&fs,dir,dir,"CYCLE")&&!va_remove(&fs,dir));
 uint64_t size=3u*1024u*1024u+13;assert(va_replace(&fs,id,size,source,&seed)&&va_commit(&fs));
 assert(va_mount(&restored,&io)&&restored.generation==1&&va_find(&restored,dir,"DATA.BIN")==id&&va_verify(&restored,id));
 unsigned char a[700],b[700];assert(va_read(&restored,id,505,a,sizeof a));source(&seed,505,b,sizeof b);assert(!memcmp(a,b,sizeof a));
 uint64_t count=reads;assert(va_read(&restored,id,505,a,32)&&reads==count);
 assert(va_begin(&restored));assert(!va_replace(&restored,id,(uint64_t)N*VA_BLOCK,source,&seed));va_abort(&restored);
 assert(va_begin(&restored)&&va_move(&restored,id,0,"MOVED.BIN"));assert(va_commit(&restored));
 assert(va_mount(&fs,&io)&&fs.generation==2&&va_find(&fs,0,"MOVED.BIN")==id);
 seed=33;assert(va_begin(&fs)&&va_replace(&fs,id,1024*1024,source,&seed));fail_header=1;assert(!va_commit(&fs)&&fs.error);fail_header=0;
 assert(va_mount(&restored,&io)&&restored.generation==2&&va_verify(&restored,id)&&restored.live.node[id-1].length==size);
 uint64_t start=restored.live.node[id-1].extent[0].start;disk[start][0]^=1;assert(!va_verify(&restored,id));disk[start][0]^=1;
 assert(va_begin(&restored)&&va_remove(&restored,id)&&va_remove(&restored,dir)&&va_commit(&restored));assert(va_mount(&fs,&io)&&!va_find(&fs,0,"MOVED.BIN"));
 printf("PASS: %llu-byte streamed file, 64-bit extents, cache hit, move, full-volume rejection, torn commit recovery, data CRC detection\n",(unsigned long long)size);
}
