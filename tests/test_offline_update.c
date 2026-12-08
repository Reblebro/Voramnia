#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "offline_update.h"
#include "state.h"
static unsigned char disk[2048][512];static unsigned fail_lba=2048,reads,writes;
static int rd(void*c,uint64_t lba,void*p){(void)c;reads++;if(lba>=2048||lba==fail_lba)return 0;memcpy(p,disk[lba],512);return 1;}
static int wr(void*c,uint64_t lba,const void*p){(void)c;writes++;if(lba!=OFFLINE_REQUEST_SECTOR)return 0;memcpy(disk[lba],p,512);return 1;}
static int flush(void*c){(void)c;return 1;}
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static void fixture(void){
 unsigned char*m=disk[5];memset(m,0,512);memcpy(m,"VORAUP01",8);m[8]=1;m[20]=16;put(m+24,777,8);
 for(unsigned i=0;i<777;i++)disk[8+i/512][i%512]=(unsigned char)(i%251);
 unsigned char data[777];for(unsigned i=0;i<777;i++)data[i]=(unsigned char)(i%251);update_sha256(data,777,m+32);
}
int main(void){
 struct state_io io={0,rd,wr,0};struct offline_report r;struct update_version v={0,0,15};
 offline_inspect(&io,v,&r);assert(r.status==OFFLINE_ABSENT&&reads==1);
 fixture();offline_inspect(&io,v,&r);assert(r.status==OFFLINE_UNAUTHENTICATED&&r.version.patch==16&&reads==4);
 disk[9][10]^=1;offline_inspect(&io,v,&r);assert(r.status==OFFLINE_BAD_DIGEST);disk[9][10]^=1;
 disk[5][8]=2;offline_inspect(&io,v,&r);assert(r.status==OFFLINE_WRONG_ARCH);disk[5][8]=1;
 disk[5][20]=15;offline_inspect(&io,v,&r);assert(r.status==OFFLINE_NOT_NEWER);disk[5][20]=16;
 disk[5][64]=1;offline_inspect(&io,v,&r);assert(r.status==OFFLINE_INVALID);disk[5][64]=0;
 put(disk[5]+24,OFFLINE_PAYLOAD_LIMIT+1,8);offline_inspect(&io,v,&r);assert(r.status==OFFLINE_INVALID);
 fixture();fail_lba=9;offline_inspect(&io,v,&r);assert(r.status==OFFLINE_IO_ERROR);
 assert(writes==0);
 fail_lba=2048;fixture();io.flush=flush;offline_inspect(&io,v,&r);
 assert(r.status==OFFLINE_UNAUTHENTICATED);
 disk[5][20]=17;assert(!offline_request(&io,v,&r)&&writes==0);disk[5][20]=16;
 disk[9][0]^=1;assert(!offline_request(&io,v,&r)&&writes==0);disk[9][0]^=1;
 assert(offline_request(&io,v,&r)&&writes==1&&!memcmp(disk[6],"VORARQ01",8)&&!memcmp(disk[6]+8,r.manifest_digest,32));
 assert(offline_cancel(&io)&&writes==2);for(unsigned i=0;i<512;i++)assert(!disk[6][i]);
 unsigned char input[257],a[32],b[32];for(unsigned i=0;i<sizeof input;i++)input[i]=(unsigned char)i;
 for(unsigned n=0;n<=sizeof input;n++){update_sha256(input,n,a);for(unsigned split=0;split<=n;split++){
  struct update_hash h;update_hash_init(&h);update_hash_feed(&h,input,split);update_hash_feed(&h,input+split,n-split);update_hash_finish(&h,b);assert(!memcmp(a,b,32));
 }}
 puts("PASS: offline mailbox bounds, version/architecture checks, digest validation, I/O failure, no writes, streaming hash partitions.");
}
