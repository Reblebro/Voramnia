#include "iwl8265_scan_rx.h"

enum { RX_PHY=0xc0,RX_MPDU=0xc1, PHY_BYTES=68, PHY_FLAGS=20, PHY_CHAN=22,
       RX_PHY_AGG=0x80,RX_PHY_BAND24=1, MPDU_PREAMBLE=4, MPDU_STATUS=4 };
static unsigned le16(const uint8_t*p){return p[0]|(unsigned)p[1]<<8;}
static uint32_t le32(const uint8_t*p){return le16(p)|(uint32_t)le16(p+2)<<16;}
int iwl8265_scan_rx_begin(struct iwl8265_scan_rx*r,uint64_t epoch,const struct iwl8265_scan_survey*s){
 if(!r||r->epoch||!s||!epoch||!s->uid||s->phase!=IWL_SCAN_PENDING||!s->channels)return 0;
 r->epoch=epoch;r->uid=s->uid;r->fresh=r->channel=0;return 1;
}
static int packet(struct iwl8265_scan_rx*r,struct iwl8265_scan_survey*s,const uint8_t*p,size_t n){
 const unsigned prior=r->fresh?r->channel:0;
 r->fresh=r->channel=0;
 if(p[1]||!(le16(p+2)&0x8000u))return 0; /* Exact legacy unsolicited traffic only. */
 const unsigned op=p[0];
 p+=4;n-=4;
 if(op==RX_PHY){
  if(n!=PHY_BYTES||p[1]>20)return 0;
  const unsigned flags=le16(p+PHY_FLAGS),chan=le16(p+PHY_CHAN);
  const int is24=chan>=1&&chan<=14;
  if((!is24&&(chan<36||chan>181))||is24!=!!(flags&RX_PHY_BAND24)||(flags&RX_PHY_AGG))return 0;
  r->channel=chan;r->fresh=1;return 0;
 }
 if(op!=RX_MPDU||!prior||n<MPDU_PREAMBLE+MPDU_STATUS)return 0;
 const unsigned count=le16(p),assist=le16(p+2);
 if(count!=n-MPDU_PREAMBLE-MPDU_STATUS||(assist&0xe000u))return 0;
 /* Firmware must report both valid FCS and no FIFO overrun. Refuse an
    encrypted result rather than feeding its bytes to a beacon parser. */
 const uint32_t status=le32(p+MPDU_PREAMBLE+count);
 if((status&0x703u)!=3)return 0;
 return iwl8265_scan_survey_beacon(s,prior,p+MPDU_PREAMBLE,count);
}
int iwl8265_scan_rx_frame(struct iwl8265_scan_rx*r,uint64_t epoch,struct iwl8265_scan_survey*s,
 const void*frame,size_t n){
 if(!r||!s||!epoch||epoch!=r->epoch||s->uid!=r->uid||
    s->phase!=IWL_SCAN_PENDING||!frame||n<4||n>IWL_RX_PAGE-4)return 0;
 return packet(r,s,frame,n);
}
int iwl8265_scan_rx_page(struct iwl8265_scan_rx*r,uint64_t epoch,struct iwl8265_scan_survey*s,
 const void*page,size_t n){
 if(!r||!s||!epoch||epoch!=r->epoch||s->uid!=r->uid||
    s->phase!=IWL_SCAN_PENDING)return 0;
 if(!page||n!=IWL_RX_PAGE)goto bad;
 const uint8_t*p=page;
 int found=0;
 for(size_t i=0;i<n;){
  const uint32_t tag=le32(p+i);
  if(tag==0x55550000u)return found;
  const size_t count=tag&0x3fffu;
  if((tag&0x3f0000u)||count<4||count>n-i-4)goto bad;
  found+=packet(r,s,p+i+4,count);
  i+=(count+4+63u)&~63u;
 }
 return found;
bad:
 r->fresh=r->channel=0;
 iwl8265_scan_survey_discard(s);
 return -1;
}
