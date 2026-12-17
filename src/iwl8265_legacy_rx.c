#include "iwl8265_legacy_rx.h"
enum { RX_STATUS_WR=0x1bc0,RX_DESC=0x1bc4,RX_POST=0x1bc8,RX_READ=0x1bcc,
       RX_CONFIG=0x1c00,RX_PRIVATE_POST=0x1c08,RX_FLUSH=0x1c10,RX_STATUS=0x1c44,
       RX_IDLE=1u<<24,RX_ACTIVE=1u<<31,RX_ENABLE_MASK=3u<<30,
       RX_256=8u<<20,RX_HOST_DEST=1u<<12,RX_TIMEOUT=0x11u<<4,RX_IGNORE_FIFO_EMPTY=4 };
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
static int layout(const struct iwl8265_rx_layout*r){
 if(!r||r->next||r->posted!=IWL_RX_POST||!r->descriptor_reg||
    (r->descriptor_reg&(IWL_RX_PAGE/256-1)))return 0;
 const uint64_t bus=(uint64_t)r->descriptor_reg<<8;
 return bus<=(1ull<<36)-IWL_RX_BYTES&&r->status_reg==(bus+IWL_RX_STATUS)/16;
}
static int pointers(const struct iwl8265_rx_io*io,const struct iwl8265_rx_layout*r){
 uint32_t base=0,status=0,post=0;
 return io->read(io->ctx,RX_DESC,&base)&&base==r->descriptor_reg&&
        io->read(io->ctx,RX_STATUS_WR,&status)&&status==r->status_reg&&
        io->read(io->ctx,RX_POST,&post)&&!post;
}
static int stop_rx(const struct iwl8265_rx_io*io){
 uint32_t cfg=0;
 /* Both reference drivers clear the channel enable and wait for idle
    before replacing pointer registers. Do not require firmware to have
    left the receiver disabled on its own. */
 return io->write(io->ctx,RX_CONFIG,0)&&
        io->read(io->ctx,RX_CONFIG,&cfg)&&cfg!=UINT32_MAX&&
        !(cfg&RX_ENABLE_MASK)&&idle(io);
}
int iwl8265_legacy_rx_prime(const struct iwl8265_rx_io*io,const struct iwl8265_rx_layout*r){
 if(!available(io)||!layout(r))return 0;
 /* Stop and verify the old RX context before changing any pointers. */
 if(!stop_rx(io))return 0;
 return io->write(io->ctx,RX_PRIVATE_POST,0)&&io->write(io->ctx,RX_FLUSH,0)&&
        io->write(io->ctx,RX_READ,0)&&io->write(io->ctx,RX_POST,0)&&
        io->write(io->ctx,RX_DESC,r->descriptor_reg)&&io->write(io->ctx,RX_STATUS_WR,r->status_reg)&&
        pointers(io,r);
}
int iwl8265_legacy_rx_activate(const struct iwl8265_rx_io*io,const struct iwl8265_rx_layout*r,int (*clock)(void*)){
 uint32_t cfg=0;
 /* Limit the first publish to eight pages. RX status and packet data
    stay inside this reservation even if the queue later stops on error.
    The local destination is the legacy host setting; PCI IRQ transport
    remains masked by the caller. We poll memory rather than handle IRQs. */
 return available(io)&&io->publish_buffers&&layout(r)&&
        io->read(io->ctx,RX_CONFIG,&cfg)&&cfg!=UINT32_MAX&&!(cfg&RX_ENABLE_MASK)&&idle(io)&&
        pointers(io,r)&&io->publish_buffers(io->ctx)&&
        io->write(io->ctx,RX_CONFIG,RX_ACTIVE|RX_256|RX_HOST_DEST|RX_TIMEOUT|RX_IGNORE_FIFO_EMPTY)&&
        io->read(io->ctx,RX_CONFIG,&cfg)&&
        (cfg&(RX_ENABLE_MASK|RX_HOST_DEST))==(uint32_t)(RX_ACTIVE|RX_HOST_DEST)&&
        (!clock||clock(io->ctx))&&io->write(io->ctx,RX_POST,r->posted);
}
int iwl8265_legacy_rx_start(const struct iwl8265_rx_io*io,const struct iwl8265_rx_layout*r){
 return iwl8265_legacy_rx_prime(io,r)&&iwl8265_legacy_rx_activate(io,r,0);
}
int iwl8265_legacy_rx_stop(const struct iwl8265_rx_io*io){
 return available(io)&&stop_rx(io);
}
