#include "iwl8265_nvm.h"

enum { NVM_ACCESS=0x88, LEGACY=0, CACHE=0, READ=0, NOT_VALID_ADDRESS=1,
       RX_UNSOLICITED=0x8000, RX_LEN_MASK=0x3fff, RX_HEADER=8, RESP_HEADER=8 };
/* Intel 8265 uses the extended layout and hardware section 10. Do not
 * request production data or share the private returned data in reports. */
static const uint8_t section_id[IWL_NVM_SECTIONS]={1,3,4,10,11,12};
static unsigned get16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void put16(uint8_t*p,unsigned w){p[0]=(uint8_t)w;p[1]=(uint8_t)(w>>8);}
static unsigned required(unsigned kind){return kind==1||kind==3||kind==12;}

void iwl8265_nvm_abort(struct iwl_nvm_reader*r){
 if(r){r->pending=0;r->failed=1;r->complete=0;}
}
static enum iwl_nvm_result reject(struct iwl_nvm_reader*r){
 iwl8265_nvm_abort(r);return IWL_NVM_ERROR;
}
int iwl8265_nvm_begin(struct iwl_nvm_reader*r,unsigned image,enum iwl8265_alive_state alive,
                      const struct iwl8265_fw_profile *profile,void*bytes,size_t size){
 if(!r)return 0;
 *r=(struct iwl_nvm_reader){0};
 if(image!=IWL8265_INIT||alive!=IWL8265_ALIVE_OK||!profile||!profile->dqa||
    profile->command_queue||profile->nvm_version!=3||
    !bytes||size<IWL_NVM_LIMIT){iwl8265_nvm_abort(r);return 0;}
 r->queue=(uint8_t)profile->command_queue;r->bytes=bytes;
 for(unsigned i=0;i<IWL_NVM_SECTIONS;i++)r->sections[i].kind=section_id[i];
 return 1;
}
int iwl8265_nvm_next(struct iwl_nvm_reader*r,uint8_t out[IWL_NVM_WIRE]){
 if(!r||!out||!r->bytes||r->failed||r->pending||r->complete||r->current>=IWL_NVM_SECTIONS)return 0;
 if(r->used>=IWL_NVM_LIMIT||r->index>=64){iwl8265_nvm_abort(r);return 0;}
 const struct iwl_nvm_section *s=r->sections+r->current;
 const unsigned left=(unsigned)(IWL_NVM_LIMIT-r->used);
 const unsigned n=left<IWL_NVM_CHUNK?left:IWL_NVM_CHUNK;
 r->sequence=(uint16_t)((r->queue<<8)|r->index++);
 r->requested=(uint16_t)n;
 out[0]=NVM_ACCESS;out[1]=LEGACY;put16(out+2,r->sequence);
 out[4]=READ;out[5]=CACHE;put16(out+6,s->kind);put16(out+8,s->length);put16(out+10,n);
 r->pending=1;return 1;
}

enum iwl_nvm_result iwl8265_nvm_receive(struct iwl_nvm_reader*r,const void*wire,size_t capacity){
 if(!r||!r->pending||r->failed||r->complete||r->current>=IWL_NVM_SECTIONS)return IWL_NVM_IGNORE;
 if(!wire||capacity<RX_HEADER)return IWL_NVM_IGNORE;
 const uint8_t*p=wire;
 const unsigned sequence=get16(p+6);
 /* Other responses, unsolicited notifications and old command slots may
    share the receive ring. They must not change what request is pending. */
 if((sequence&RX_UNSOLICITED)||sequence!=r->sequence)return IWL_NVM_IGNORE;
 if(p[4]!=NVM_ACCESS||p[5]!=LEGACY)return reject(r);
 const unsigned length=get16(p)&RX_LEN_MASK;
 if(length<4+RESP_HEADER||length>capacity-4)return reject(r);
 const unsigned offset=get16(p+8), count=get16(p+10), kind=get16(p+12), status=get16(p+14);
 struct iwl_nvm_section*s=r->sections+r->current;
 if(offset!=s->length||kind!=s->kind||count>r->requested||
    length!=4+RESP_HEADER+count||r->used>IWL_NVM_LIMIT||count>IWL_NVM_LIMIT-r->used||
    (status&&!(status==NOT_VALID_ADDRESS&&!count)))return reject(r);
 /* A missing optional section or exact-block EOF can be reported as
    INVALID_ADDRESS. An empty mandatory section is never usable. */
 if(!count&&!s->length&&required(kind))return reject(r);
 if(count){
  for(unsigned i=0;i<count;i++)r->bytes[r->used+i]=p[16+i];
  r->used+=count;s->length=(uint16_t)(s->length+count);
 }
 r->pending=0;
 if(count==r->requested){
  /* A full final chunk hitting the total bound does not prove EOF. */
  if(r->used==IWL_NVM_LIMIT)return reject(r);
  return IWL_NVM_ACCEPTED;
 }
 if(++r->current==IWL_NVM_SECTIONS){
  if(!r->sections[3].length&&!r->sections[4].length)return reject(r);
  r->complete=1;return IWL_NVM_COMPLETE;
 }
 r->sections[r->current].begin=(uint16_t)r->used;
 return IWL_NVM_ACCEPTED;
}
