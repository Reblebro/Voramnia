#include "iwl8265_rx.h"
static uint32_t le32(const uint8_t*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
int iwl8265_rx_prepare(void*bytes,size_t size,uint64_t bus,struct iwl8265_rx_layout*out){
 if(!out)return 0;
 out->posted=out->next=out->descriptor_reg=out->status_reg=0;
 if(!bytes||size<IWL_RX_BYTES||!bus||(bus&(IWL_RX_PAGE-1u))||
    bus>(1ull<<36)-IWL_RX_BYTES)return 0;
 uint8_t*p=bytes;
 for(size_t i=0;i<IWL_RX_BYTES;i++)p[i]=0;
 for(unsigned slot=0;slot<IWL_RX_POST;slot++){
  /* Legacy 8265 uses physical bits 35:8 in each 32-bit RBD. The
   * descriptor block and status are kept separate from packet writes. */
  uint32_t encoded=(uint32_t)((bus+(uint64_t)(slot+1)*IWL_RX_PAGE)>>8);
  for(unsigned i=0;i<4;i++)p[slot*4+i]=(uint8_t)(encoded>>(i*8));
 }
 out->descriptor_reg=(uint32_t)(bus>>8);
 out->status_reg=(uint32_t)((bus+IWL_RX_STATUS)>>4);
 out->posted=IWL_RX_POST;
 return 1;
}
/* Last read before exposing the RAM: no pointer outside the allocation
 * or status/descriptor collision; unused slots must not advertise pages. */
int iwl8265_rx_verify(const void*bytes,size_t size,uint64_t bus,const struct iwl8265_rx_layout*q){
 if(!bytes||!q||size!=IWL_RX_BYTES||!bus||(bus&(IWL_RX_PAGE-1u))||
    bus>(1ull<<36)-IWL_RX_BYTES||q->posted!=IWL_RX_POST||q->next||
    q->descriptor_reg!=(uint32_t)(bus>>8)||q->status_reg!=(uint32_t)((bus+IWL_RX_STATUS)>>4))return 0;
 const uint8_t*p=bytes;
 for(unsigned slot=0;slot<IWL_RX_SLOTS;slot++){
  const uint32_t expected=slot<IWL_RX_POST?(uint32_t)((bus+(uint64_t)(slot+1)*IWL_RX_PAGE)>>8):0;
  if(le32(p+slot*4)!=expected)return 0;
 }
 for(unsigned i=IWL_RX_STATUS;i<IWL_RX_STATUS+16;i++)if(p[i])return 0;
 return 1;
}
int iwl8265_rx_completed(struct iwl8265_rx_layout*q,const void*bytes,size_t size,
                         enum iwl8265_alive_state*result){
 if(!result)return -1;
 *result=IWL8265_ALIVE_INVALID;
 if(!q||!bytes||size<IWL_RX_BYTES||q->posted!=IWL_RX_POST||q->next>q->posted)return -1;
 const uint8_t*p=bytes;
 /* High status flags are not part of the completion index. Reject an
  * out-of-window index, rather than wrapping into a posted buffer. */
 unsigned closed=p[IWL_RX_STATUS]|((unsigned)(p[IWL_RX_STATUS+1]&15)<<8);
 if(closed<q->next||closed>q->posted)return -1;
 while(q->next<closed){
  const uint8_t*page=p+(size_t)(++q->next)*IWL_RX_PAGE;
  for(unsigned offset=0;offset<=IWL_RX_PAGE-8;){
   uint32_t tag=le32(page+offset);
   if(tag==0x55550000)break;
   unsigned len=tag&0x3fffu;
   if(len<4||len>IWL_RX_PAGE-4-offset)break;
   enum iwl8265_alive_state r=iwl8265_rx_alive(page+offset,len+4);
   if(r){*result=r;return 1;}
   offset+=(len+4+63)&~63u;
  }
 }
 return 0;
}
