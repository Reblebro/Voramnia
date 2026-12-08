#include "offline_update.h"
#include "state.h"
void offline_inspect(const struct state_io*io,struct update_version current,struct offline_report*out){
 unsigned char sector[STATE_SECTOR],hash[32];struct update_manifest m;
 out->version.major=out->version.minor=out->version.patch=0;
 for(unsigned i=0;i<32;i++)out->manifest_digest[i]=0;
 out->status=OFFLINE_IO_ERROR;
 if(!io||!io->read||!io->read(io->ctx,OFFLINE_MANIFEST_SECTOR,sector))return;
 unsigned nonzero=0;for(unsigned i=0;i<STATE_SECTOR;i++)nonzero|=sector[i];
 if(!nonzero){out->status=OFFLINE_ABSENT;return;}
 out->status=OFFLINE_INVALID;
 for(unsigned i=UPDATE_MANIFEST_SIZE;i<STATE_SECTOR;i++)if(sector[i])return;
 if(!update_manifest_parse(sector,UPDATE_MANIFEST_SIZE,&m)||m.size>OFFLINE_PAYLOAD_LIMIT)return;
 update_sha256(sector,UPDATE_MANIFEST_SIZE,out->manifest_digest);
 out->version.major=m.version.major;out->version.minor=m.version.minor;out->version.patch=m.version.patch;
 if(m.arch!=UPDATE_ARCH_X64){out->status=OFFLINE_WRONG_ARCH;return;}
 if(update_version_compare(m.version,current)<=0){out->status=OFFLINE_NOT_NEWER;return;}
 struct update_hash h;update_hash_init(&h);
 uint64_t remaining=m.size,lba=OFFLINE_PAYLOAD_SECTOR;
 while(remaining){
  if(!io->read(io->ctx,lba++,sector)){out->status=OFFLINE_IO_ERROR;return;}
  unsigned take=remaining>STATE_SECTOR?STATE_SECTOR:(unsigned)remaining;
  update_hash_feed(&h,sector,take);remaining-=take;
 }
 update_hash_finish(&h,hash);unsigned diff=0;for(unsigned i=0;i<32;i++)diff|=hash[i]^m.sha256[i];
 out->status=diff?OFFLINE_BAD_DIGEST:OFFLINE_UNAUTHENTICATED;
}

static int write_request(const struct state_io*io,const unsigned char*p){
 unsigned char check[STATE_SECTOR];
 if(!io||!io->write||!io->flush||!io->read||!io->write(io->ctx,OFFLINE_REQUEST_SECTOR,p)||!io->flush(io->ctx)||!io->read(io->ctx,OFFLINE_REQUEST_SECTOR,check))return 0;
 for(unsigned i=0;i<STATE_SECTOR;i++)if(p[i]!=check[i])return 0;
 return 1;
}
int offline_request(const struct state_io*io,struct update_version current,const struct offline_report*seen){
 if(!seen||seen->status!=OFFLINE_UNAUTHENTICATED)return 0;
 struct offline_report fresh;offline_inspect(io,current,&fresh);
 if(fresh.status!=OFFLINE_UNAUTHENTICATED)return 0;
 for(unsigned i=0;i<32;i++)if(fresh.manifest_digest[i]!=seen->manifest_digest[i])return 0;
 unsigned char p[STATE_SECTOR];static const unsigned char magic[8]={'V','O','R','A','R','Q','0','1'};
 for(unsigned i=0;i<STATE_SECTOR;i++)p[i]=0;
 for(unsigned i=0;i<8;i++)p[i]=magic[i];
 for(unsigned i=0;i<32;i++)p[8+i]=fresh.manifest_digest[i];
 return write_request(io,p);
}
int offline_cancel(const struct state_io*io){
 unsigned char p[STATE_SECTOR];for(unsigned i=0;i<STATE_SECTOR;i++)p[i]=0;
 return write_request(io,p);
}
