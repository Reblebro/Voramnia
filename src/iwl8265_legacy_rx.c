#include "iwl8265_legacy_rx.h"
enum { RX_STATUS_WR=0x1bc0,RX_DESC=0x1bc4,RX_POST=0x1bc8,RX_READ=0x1bcc,
       RX_CONFIG=0x1c00,RX_PRIVATE_POST=0x1c08,RX_FLUSH=0x1c10,RX_STATUS=0x1c44,
       RX_IDLE=1u<<24,RX_ACTIVE=1u<<31,RX_ENABLE_MASK=3u<<30,
       RX_256=8u<<20,RX_TIMEOUT=0x11u<<4,RX_IGNORE_FIFO_EMPTY=4 };
static int available(const struct iwl8265_rx_io*io){
 return io&&io->bar_bytes>=RX_STATUS+4&&io->read&&io->write&&io->wait_us;
}
static int idle(const struct iwl8265_rx_io*io){
 for(unsigned i=0;i<=100;i++){
  uint32_t state=0;
  if(!io->read(io->ctx,RX_STATUS,&state)||state==UINT32_MAX)return 0;
  if(state&RX_IDLE)return 1;
  if(i==100||!io->wait_us(io->ctx,10))return 0;
 }
 return 0;
}
int iwl8265_legacy_rx_start(const struct iwl8265_rx_io*io,const struct iwl8265_rx_layout*r){
 if(!available(io)||!io->publish_buffers||!r||r->next||r->posted!=IWL_RX_POST||
    !r->descriptor_reg||(r->descriptor_reg&(IWL_RX_PAGE/256-1)))return 0;
 const uint64_t bus=(uint64_t)r->descriptor_reg<<8;
 if(bus>(1ull<<36)-IWL_RX_BYTES||r->status_reg!=(bus+IWL_RX_STATUS)/16)return 0;
 uint32_t cfg=0;
 if(!io->read(io->ctx,RX_CONFIG,&cfg)||cfg==UINT32_MAX||(cfg&RX_ENABLE_MASK)||!idle(io))
  return 0; /* Don't overwrite a previously active queue's pointers. */
 if(!io->write(io->ctx,RX_PRIVATE_POST,0)||!io->write(io->ctx,RX_FLUSH,0)||
    !io->write(io->ctx,RX_READ,0)||!io->write(io->ctx,RX_POST,0)||
    !io->write(io->ctx,RX_DESC,r->descriptor_reg)||!io->write(io->ctx,RX_STATUS_WR,r->status_reg)||
    !io->publish_buffers(io->ctx))return 0;
 /* Legacy 256 x 4-KiB ring. This policy polls status, no host IRQ routing. */
 if(!io->write(io->ctx,RX_CONFIG,RX_ACTIVE|RX_256|RX_TIMEOUT|RX_IGNORE_FIFO_EMPTY)||
    !io->read(io->ctx,RX_CONFIG,&cfg)||(cfg&RX_ENABLE_MASK)!=(uint32_t)RX_ACTIVE)return 0;
 return io->write(io->ctx,RX_POST,r->posted)!=0;
}
int iwl8265_legacy_rx_stop(const struct iwl8265_rx_io*io){
 uint32_t config=0;
 return available(io)&&io->write(io->ctx,RX_CONFIG,0)&&
        io->read(io->ctx,RX_CONFIG,&config)&&config!=UINT32_MAX&&
        !(config&RX_ENABLE_MASK)&&idle(io);
}
