#ifndef VORAMNIA_IWL8265_BOOT_STREAM_H
#define VORAMNIA_IWL8265_BOOT_STREAM_H
#include "iwl8265_boot_core.h"

/* The INIT and regular firmware owners stream the same pinned file with the same strict
 * ticket and CPU/section ordering. Caller owns an exposed staging page
 * range and must stop the device on every return. */
static inline int iwl8265_stream_firmware(struct iwl8265_upload*upload,
 const struct iwl8265_boot_ops*ops,const struct iwl_boot_window*stage,const void*fw,size_t size){
 unsigned cpu=1,sections=0;
 struct iwl8265_chunk chunk;
 int next;
 while((next=iwl8265_upload_next(upload,&chunk))==1){
  if(chunk.cpu!=cpu){
   if(cpu!=1||chunk.cpu!=2||ops->cpu_done(ops->ctx,1)!=1)return 0;
   cpu=2;sections=0;
  }
  if(chunk.source>size||chunk.length>size-chunk.source)return 0;
  const unsigned char*source=(const unsigned char*)fw+chunk.source;
  unsigned char*dst=stage->host;
  for(unsigned i=0;i<chunk.length;i++)dst[i]=source[i];
  struct iwl8265_fh_write writes[IWL8265_FH_WRITES];uint32_t complete=0;
  if(!iwl8265_upload_fh(&chunk,stage->bus,writes)||
     ops->transfer(ops->ctx,&chunk,writes,&complete)!=1||
     !iwl8265_upload_complete(upload,complete,1))return 0;
  if(chunk.section_done&&ops->section(ops->ctx,cpu,++sections)!=1)return 0;
 }
 if(next||cpu!=2||ops->cpu_done(ops->ctx,2)!=1)return 0;
 return 1;
}
#endif
