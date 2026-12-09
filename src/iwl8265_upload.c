#include "iwl8265_upload.h"
#include "update_manifest.h"
/* Intel API-36 image verified with the linux-firmware distribution.
 * Pin just this known image until a trusted firmware update policy exists.
 * Never treat a successfully parsed TLV as authority to write hardware. */
static const unsigned char pinned[32]={
 0x13,0x36,0xaf,0xcd,0x02,0x8e,0xd0,0x94,0xd1,0xfe,0x33,0x89,0x3c,0x84,0xc2,0x73,
 0xbb,0x57,0x11,0xbe,0x52,0x97,0x00,0x40,0x34,0x4a,0x75,0xa1,0x2f,0x27,0x6d,0x56
};
enum { EXT_BEGIN=0x40000, EXT_END_EXCLUSIVE=0x58000 };
int iwl8265_firmware_matches(const void*source,size_t size){
 if(!source||size!=2432528)return 0;
 unsigned char sha[32];unsigned diff=0;
 update_sha256(source,size,sha);
 for(unsigned i=0;i<32;i++)diff|=(unsigned)(sha[i]^pinned[i]);
 return !diff;
}
int iwl8265_upload_begin(struct iwl8265_upload*u,const void*source,size_t size,
                         unsigned phase,unsigned limit){
 if(!u)return 0;
 u->failed=1;u->pending=0;u->image.used=0;
 if(phase>IWL8265_RUNTIME||limit<4096||limit>IWL8265_CHUNK_MAX||(limit&4095)||
    !iwl8265_firmware_matches(source,size)||!iwl8265_parse(source,size,&u->image))return 0;
 u->phase=phase;u->cursor=u->offset=u->serial=0;u->max_chunk=limit;
 u->failed=0;
 return 1;
}
int iwl8265_upload_next(struct iwl8265_upload*u,struct iwl8265_chunk*out){
 if(!u||!out||u->failed||u->pending)return -1;
 while(u->cursor<u->image.used){
  const struct iwl8265_span*s=&u->image.span[u->cursor];
  if(s->phase!=u->phase||s->region==IWL8265_PAGING){u->cursor++;continue;}
  uint32_t dest=s->raw_destination+u->offset;
  uint32_t n=s->length-u->offset;
  if(n>u->max_chunk)n=u->max_chunk;
  unsigned extended=dest>=EXT_BEGIN&&dest<EXT_END_EXCLUSIVE;
  uint32_t cut=dest<EXT_BEGIN?EXT_BEGIN:extended?EXT_END_EXCLUSIVE:UINT32_MAX;
  if(n>cut-dest)n=cut-dest; /* Don't cross an SRAM bank transition. */
  u->current=(struct iwl8265_chunk){
   .source=s->offset+u->offset,.destination=dest,.length=n,.ticket=++u->serial,
   .cpu=s->region+1,.section_done=(n==s->length-u->offset),.extended=extended
  };
  u->pending=1;*out=u->current;
  return 1;
 }
 return 0;
}
int iwl8265_upload_complete(struct iwl8265_upload*u,uint32_t ticket,int success){
 if(!u||u->failed||!u->pending||ticket!=u->current.ticket)return 0;
 u->pending=0;
 if(!success){u->failed=1;return 0;}
 if(u->current.section_done){u->cursor++;u->offset=0;}
 else u->offset+=u->current.length;
 return 1;
}
int iwl8265_upload_fh(const struct iwl8265_chunk*c,uint64_t dma,struct iwl8265_fh_write*out){
 if(!c||!out||!c->ticket||c->cpu<1||c->cpu>2||!c->length||c->length>IWL8265_CHUNK_MAX||
    (dma&3)||dma>=1ull<<36||c->length>(1ull<<36)-dma||
    c->length>UINT32_MAX-c->destination)return 0;
 const unsigned extended=c->destination>=EXT_BEGIN&&c->destination<EXT_END_EXCLUSIVE;
 if(c->extended!=extended||
    (c->destination<EXT_BEGIN&&c->length>EXT_BEGIN-c->destination)||
    (extended&&c->length>EXT_END_EXCLUSIVE-c->destination))return 0;
 /* Legacy Flow Handler service channel 9, documented in iwl-fh.h. */
 out[0]=(struct iwl8265_fh_write){0x1e20,0};
 out[1]=(struct iwl8265_fh_write){0x19c8,c->destination};
 out[2]=(struct iwl8265_fh_write){0x1948,(uint32_t)dma};
 out[3]=(struct iwl8265_fh_write){0x194c,(uint32_t)(dma>>32)<<28|c->length};
 out[4]=(struct iwl8265_fh_write){0x1e28,0x00101003};
 out[5]=(struct iwl8265_fh_write){0x1e20,0x80100000};
 return 1;
}

enum iwl8265_alive_state iwl8265_rx_alive(const void*rx,size_t capacity){
 if(!rx||capacity<8)return IWL8265_ALIVE_INVALID;
 const uint8_t*p=rx;
 /* FH frame size excludes len_n_flags but includes the narrow header.
  * Require a firmware-originated legacy notification, not a command reply. */
 unsigned frame=p[0]|((unsigned)(p[1]&0x3f)<<8);
 if((frame!=68&&frame!=112)||frame>capacity-4||
    p[4]!=1||p[5]!=0||!(p[7]&0x80))return IWL8265_ALIVE_INVALID;
 unsigned status=p[8]|((unsigned)p[9]<<8);
 if(status==0xdead)return IWL8265_ALIVE_ERROR;
 if(status!=0xcafe)return IWL8265_ALIVE_INVALID;
 return p[10]&1?IWL8265_ALIVE_RADIO_BLOCKED:IWL8265_ALIVE_OK;
}
