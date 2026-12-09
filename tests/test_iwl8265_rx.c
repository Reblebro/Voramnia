#include "iwl8265_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned char dma[IWL_RX_BYTES+8];
static uint32_t read32(const unsigned char*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void alive(unsigned char*p,unsigned len,unsigned flags){
 p[0]=len;p[4]=1;p[7]=0x80;p[8]=0xfe;p[9]=0xca;p[10]=flags;
}
int main(void){
 struct iwl8265_rx_layout q;
 enum iwl8265_alive_state state;
 const uint64_t bus=(1ull<<36)-IWL_RX_BYTES;
 memset(dma,0xa5,sizeof dma);
 assert(!iwl8265_rx_prepare(dma,IWL_RX_BYTES-1,bus,&q)&&!q.posted);
 assert(!iwl8265_rx_prepare(dma,sizeof dma,bus+4096,&q));
 assert(!iwl8265_rx_prepare(dma,sizeof dma,bus-1,&q));
 assert(iwl8265_rx_prepare(dma,sizeof dma,bus,&q));
 assert(q.descriptor_reg==(bus>>8)&&q.status_reg==((bus+IWL_RX_STATUS)>>4)&&q.posted==IWL_RX_POST);
 for(unsigned i=0;i<IWL_RX_POST;i++)assert(read32(dma+4*i)==((bus+4096ull*(i+1))>>8));
 assert(read32(dma+4*IWL_RX_POST)==0&&read32(dma+IWL_RX_STATUS)==0);
 assert(iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));
 dma[17]^=1;assert(!iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));dma[17]^=1;
 dma[IWL_RX_POST*4]=1;assert(!iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));dma[IWL_RX_POST*4]=0;
 dma[IWL_RX_STATUS+15]=1;assert(!iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));dma[IWL_RX_STATUS+15]=0;
 q.status_reg++;assert(!iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));q.status_reg--;
 assert(iwl8265_rx_verify(dma,IWL_RX_BYTES,bus,&q));
 for(size_t i=IWL_RX_BYTES;i<sizeof dma;i++)assert(dma[i]==0xa5);
 alive(dma+4096,68,0);
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==0&&!state&&!q.next);
 dma[IWL_RX_STATUS]=IWL_RX_POST+1;
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==-1&&!q.next);
 dma[IWL_RX_STATUS]=1;
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==1&&state==IWL8265_ALIVE_OK&&q.next==1);
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==0&&!state);
 dma[IWL_RX_STATUS]=0;
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==-1);
 dma[IWL_RX_STATUS]=3;
 dma[8192]=0xff;dma[8193]=0x3f; /* Oversize frame, cannot reach next buffer. */
 dma[12288]=4;dma[12288+4]=0xfe; /* Unrelated packet before aligned ALIVE. */
 alive(dma+12288+64,112,1);
 assert(iwl8265_rx_completed(&q,dma,sizeof dma,&state)==1&&state==IWL8265_ALIVE_RADIO_BLOCKED&&q.next==3);
 puts("PASS: legacy 8265 receive layout, DMA bounds, and completed-only ALIVE parsing");
}
