#include "iwl8265_scan.h"

static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static int rx20(unsigned flags){
 return (flags&0x101u)==0x101u&&flags!=0xffffu; /* VALID and 20 MHz, never erased data */
}

int iwl8265_scan_board_read(const struct iwl_nvm_reader*r,struct iwl8265_scan_board*out){
 if(!out)return 0;
 *out=(struct iwl8265_scan_board){0};
 if(!r||!r->bytes||!r->complete||r->failed||r->pending||r->used>IWL_NVM_LIMIT||
    r->current!=IWL_NVM_SECTIONS)return 0;
 static const unsigned types[]={1,3,4,10,11,12};
 size_t consumed=0;
 for(unsigned i=0;i<IWL_NVM_SECTIONS;i++){
  const struct iwl_nvm_section*s=r->sections+i;
  if(s->kind!=types[i]||s->begin!=consumed||s->length>r->used-consumed)return 0;
  consumed+=s->length;
 }
 if(consumed!=r->used||r->sections[0].length<4||r->sections[5].length<8)return 0;
 const uint32_t version=le32(r->bytes+r->sections[0].begin);
 if(version<0xa1d||version>UINT16_MAX)return 0;
 const unsigned lar_at=(version<0xe39?0x4c7u:0x507u)*2;
 const uint8_t*reg=r->bytes+r->sections[1].begin;
 if(r->sections[1].length<lar_at+2)return 0;
 const uint32_t phy=le32(r->bytes+r->sections[5].begin+4);
 if(phy==UINT32_MAX||!(phy&3u))return 0;
 const uint32_t radio=le32(r->bytes+r->sections[5].begin);
 if(radio==UINT32_MAX)return 0;
 struct iwl8265_scan_board b={.nvm_version=version,.bands=phy&3u,.lar=(le16(reg+lar_at)&7u)!=0,
                              .tx_ant=(radio>>24)&15u,.rx_ant=(radio>>28)&15u};
 for(unsigned i=0;i<IWL_SCAN_BOARD_CHANNELS;i++)
  if((b.bands&(i<14?1u:2u))&&rx20(le16(reg+2*i)))b.rx20|=1ull<<i;
 if(!b.rx20)return 0;
 *out=b;
 return 1;
}

