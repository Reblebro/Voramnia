#include "persist_update.h"
#include "update_manifest.h"

static uint32_t le32(const unsigned char*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void put_le32(unsigned char*p,uint32_t v){
 p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);
 p[2]=(unsigned char)(v>>16);p[3]=(unsigned char)(v>>24);
}
static int equal(const unsigned char*a,const unsigned char*b,size_t n){
 for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;
 return 1;
}

enum persist_update_status persist_update_write(const struct signed_update_io*io,const char*staging_path,
 const unsigned char*payload,size_t len,unsigned char*workspace,size_t cap){
 if(!io||!io->write_file||!io->read_file||!staging_path||!*staging_path||!workspace)
  return PU_IO_ERROR;
 if(!payload&&len)return PU_IO_ERROR;
 if(!len)return PU_BAD_HEADER;
 if(len>SIGNED_UPDATE_PAYLOAD_LIMIT)return PU_TOO_LARGE;
 if(cap<PERSIST_UPDATE_HEADER_SIZE||cap-PERSIST_UPDATE_HEADER_SIZE<len)return PU_IO_ERROR;
 const size_t total=PERSIST_UPDATE_HEADER_SIZE+len;
 unsigned char expected[32];
 update_sha256(payload,len,expected);
 for(size_t i=0;i<8;i++)workspace[i]=(unsigned char)PERSIST_UPDATE_MAGIC[i];
 put_le32(workspace+8,PERSIST_UPDATE_VERSION);
 put_le32(workspace+12,(uint32_t)len);
 for(size_t i=0;i<32;i++)workspace[16+i]=expected[i];
 for(size_t i=0;i<len;i++)workspace[PERSIST_UPDATE_HEADER_SIZE+i]=payload[i];
 if(!io->write_file(io->ctx,staging_path,workspace,total))return PU_SHORT_WRITE;
 size_t got=0;
 int r=io->read_file(io->ctx,staging_path,workspace,cap,&got);
 if(r==-2)return PU_READBACK_MISMATCH;
 if(r==0)return PU_READBACK_MISMATCH;
 if(r<0)return PU_IO_ERROR;
 if(got!=total)return PU_READBACK_MISMATCH;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MAGIC[i])
  return PU_READBACK_MISMATCH;
 if(le32(workspace+8)!=PERSIST_UPDATE_VERSION||le32(workspace+12)!=len)
  return PU_READBACK_MISMATCH;
 unsigned char stored[32],actual[32];
 for(size_t i=0;i<32;i++)stored[i]=workspace[16+i];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,len,actual);
 if(!equal(actual,stored,32)||!equal(stored,expected,32))return PU_BAD_CHECKSUM;
 if(!equal(workspace+PERSIST_UPDATE_HEADER_SIZE,payload,len))return PU_READBACK_MISMATCH;
 return PU_OK;
}

enum persist_update_status persist_update_verify(const struct signed_update_io*io,const char*staging_path,
 unsigned char*workspace,size_t cap,size_t*payload_len){
 if(payload_len)*payload_len=0;
 if(!io||!io->read_file||!staging_path||!*staging_path||!workspace)return PU_IO_ERROR;
 size_t got=0;
 int r=io->read_file(io->ctx,staging_path,workspace,cap,&got);
 if(r==0)return PU_NOT_STAGED;
 if(r==-2)return PU_TOO_LARGE;
 if(r<0)return PU_IO_ERROR;
 if(got<PERSIST_UPDATE_HEADER_SIZE)return PU_TRUNCATED;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MAGIC[i])
  return PU_BAD_HEADER;
 if(le32(workspace+8)!=PERSIST_UPDATE_VERSION)return PU_BAD_HEADER;
 uint32_t len=le32(workspace+12);
 if(!len)return PU_BAD_HEADER;
 if(len>SIGNED_UPDATE_PAYLOAD_LIMIT)return PU_TOO_LARGE;
 size_t total=PERSIST_UPDATE_HEADER_SIZE+(size_t)len;
 if(got<total)return PU_TRUNCATED;
 if(got>total)return PU_READBACK_MISMATCH;
 unsigned char digest[32];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,len,digest);
 if(!equal(digest,workspace+16,32))return PU_BAD_CHECKSUM;
 if(payload_len)*payload_len=(size_t)len;
 return PU_OK;
}

enum persist_update_status persist_update_apply(const struct signed_update_io*io,const char*staging_path,
 const char*target_path,unsigned char*workspace,size_t cap,size_t*applied_len){
 if(applied_len)*applied_len=0;
 if(!io||!io->read_file||!io->replace_file||!staging_path||!*staging_path||
    !target_path||!*target_path||!workspace)return PU_IO_ERROR;
 size_t len=0;
 enum persist_update_status st=persist_update_verify(io,staging_path,workspace,cap,&len);
 if(st!=PU_OK)return st;
 unsigned char expected[32];
 for(size_t i=0;i<32;i++)expected[i]=workspace[16+i];
 if(!io->replace_file(io->ctx,target_path,workspace+PERSIST_UPDATE_HEADER_SIZE,len))
  return PU_SHORT_WRITE;
 size_t got=0;
 int r=io->read_file(io->ctx,target_path,workspace,cap,&got);
 if(r!=1||got!=len)return PU_READBACK_MISMATCH;
 unsigned char actual[32];
 update_sha256(workspace,len,actual);
 if(!equal(actual,expected,32))return PU_BAD_CHECKSUM;
 if(applied_len)*applied_len=len;
 return PU_APPLIED;
}

const char *persist_update_status_text(enum persist_update_status status){
 switch(status){
 case PU_OK:return "UPDATE STAGED AND READ-BACK VERIFIED";
 case PU_IO_ERROR:return "UPDATE STORE I/O ERROR - NOT APPLIED";
 case PU_TOO_LARGE:return "UPDATE LENGTH OVER LIMIT - NOT APPLIED";
 case PU_SHORT_WRITE:return "STAGING WRITE SHORT - NOT APPLIED";
 case PU_READBACK_MISMATCH:return "STAGING READ-BACK MISMATCH - NOT APPLIED";
 case PU_BAD_CHECKSUM:return "STAGING CHECKSUM MISMATCH - NOT APPLIED";
 case PU_TRUNCATED:return "STAGING RECORD TRUNCATED - NOT APPLIED";
 case PU_BAD_HEADER:return "STAGING HEADER INVALID - NOT APPLIED";
 case PU_NOT_STAGED:return "NO VERIFIED STAGED UPDATE - APPLY REFUSED";
 case PU_APPLIED:return "STAGED UPDATE APPLIED AND VERIFIED";
 default:return "UNKNOWN STAGED UPDATE STATUS";
 }
}
