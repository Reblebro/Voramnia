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
/* Independent sparse fixture: an extent starts above the 32-bit LBA boundary.
   This tests addressing and mount arithmetic, not a full multi-terabyte write. */
static unsigned char metadata[VA_DATA_START][VA_BLOCK];
static uint64_t high_start=(UINT64_C(1)<<32)+4096;
static uint64_t high_length=(UINT64_C(1)<<32)+129;
static uint64_t high_blocks=(UINT64_C(1)<<33);
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static uint32_t crc_more(uint32_t c,const unsigned char*p,unsigned n){for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return c;}
static int sparse_read(void*c,uint64_t lba,void*p){
 (void)c;if(lba>=high_blocks)return 0;
 if(lba<VA_DATA_START){memcpy(p,metadata[lba],VA_BLOCK);return 1;}
 if(lba<high_start)return 0;
 unsigned char*b=p;for(unsigned i=0;i<VA_BLOCK;i++)b[i]=(unsigned char)(((lba-high_start)*VA_BLOCK+i)*17+9);return 1;
}
static void sparse_test(void){
 va_header(metadata[0],high_blocks);
 unsigned char*r=metadata[2];r[0]=VA_FILE;r[1]=1;put(r+8,high_length,8);memcpy(r+24,"LARGE.BIN",9);put(r+64,high_start,8);put(r+72,(high_length+511)/512,8);
 unsigned char*h=metadata[1];memcpy(h,"VORAAMTX",8);put(h+8,1,8);uint32_t crc=~0u;for(unsigned i=2;i<2+VA_META_BLOCKS;i++)crc=crc_more(crc,metadata[i],512);put(h+16,~crc,4);put(h+508,~crc_more(~0u,h,508),4);
 va_io big={0,high_blocks,sparse_read,0,0};assert(va_mount(&fs,&big)&&!va_begin(&fs));
 unsigned id=va_find(&fs,0,"LARGE.BIN");assert(id&&fs.live.node[id-1].length==high_length);
 unsigned char a[129],b[129];unsigned seed=9;uint64_t at=UINT64_C(1)<<32;
 assert(va_read(&fs,id,at,a,sizeof a));source(&seed,at,b,sizeof b);assert(!memcmp(a,b,sizeof a));
 assert(!va_read(&fs,id,at,a,130)&&!va_read(&fs,id,UINT64_MAX,a,1));
 /* Reject structurally invalid but correctly checksummed extents. */
 put(r+64,high_blocks-1,8);crc=~0u;for(unsigned i=2;i<2+VA_META_BLOCKS;i++)crc=crc_more(crc,metadata[i],512);put(h+16,~crc,4);put(h+508,~crc_more(~0u,h,508),4);
 assert(!va_mount(&fs,&big));
 puts("PASS: sparse >4GiB file read, >32-bit LBA, read-only mount, overflow/bounds rejection");
}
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
 sparse_test();
 printf("PASS: %llu-byte streamed file, 64-bit extents, cache hit, move, full-volume rejection, torn commit recovery, data CRC detection\n",(unsigned long long)size);
}
