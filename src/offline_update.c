#include "offline_update.h"
#include "state.h"
void offline_inspect(const struct state_io*io,struct update_version current,struct offline_report*out){
 unsigned char sector[STATE_SECTOR],hash[32];struct update_manifest m;
 out->version.major=out->version.minor=out->version.patch=0;
 out->status=OFFLINE_IO_ERROR;
 if(!io||!io->read||!io->read(io->ctx,OFFLINE_MANIFEST_SECTOR,sector))return;
 unsigned nonzero=0;for(unsigned i=0;i<STATE_SECTOR;i++)nonzero|=sector[i];
 if(!nonzero){out->status=OFFLINE_ABSENT;return;}
 out->status=OFFLINE_INVALID;
 for(unsigned i=UPDATE_MANIFEST_SIZE;i<STATE_SECTOR;i++)if(sector[i])return;
 if(!update_manifest_parse(sector,UPDATE_MANIFEST_SIZE,&m)||m.size>OFFLINE_PAYLOAD_LIMIT)return;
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
