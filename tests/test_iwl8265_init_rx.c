#include "iwl8265_init_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define RX_BUS 0xe80000000ull
#define TX_BUS 0xe90000000ull
#define SCD 0x804000u
static _Alignas(IWL_RX_PAGE) uint8_t rx[IWL_INIT_RX_BYTES],tx[IWL_CMD_ARENA_BYTES];
static uint8_t nvm[IWL_NVM_LIMIT+1],fw[2432528];
static struct iwl8265_init_rx q;
static struct iwl8265_command c;
static struct iwl8265_fw_profile profile={.dqa=1,.nvm_version=3};
static struct iwl8265_init_command_buffers buf={tx,nvm,sizeof tx,sizeof nvm,TX_BUS};
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){w16(p,v);w16(p+2,v>>16);}
static unsigned r16(const uint8_t*p){return p[0]|(unsigned)p[1]<<8;}
static uint32_t r32(const uint8_t*p){return r16(p)|(uint32_t)r16(p+2)<<16;}
static uint8_t*page(unsigned index){assert(index<IWL_INIT_RX_PAGES);return rx+(index+1)*IWL_RX_PAGE;}
static void close_at(unsigned exclusive){w16(rx+IWL_RX_STATUS,exclusive);}
static void finish(uint8_t*p){w32(p,0x55550000);}
static void alive(uint8_t*p){
 w32(p,68);p[4]=1;p[7]=0x80;w16(p+8,0xcafe);w32(p+48,SCD);
 finish(p+128);
}
static void response(uint8_t*p,const uint8_t*cmd,unsigned bytes,unsigned status){
 w32(p,12+bytes);memcpy(p+4,cmd,4);
 w16(p+8,r16(cmd+8));w16(p+10,bytes);w16(p+12,r16(cmd+6));w16(p+14,status);
 memset(p+16,0x4d,bytes);finish(p+((16+bytes+63)&~63u));
}
static void start(void){
 memset(rx,0x7d,sizeof rx);
 memset(nvm,0x5a,sizeof nvm);
 assert(iwl8265_init_rx_prepare(&q,rx,sizeof rx,RX_BUS));
 assert(q.descriptor_reg==RX_BUS>>8&&q.status_reg==(RX_BUS+IWL_RX_STATUS)>>4);
}
static void publish(unsigned expected){
 uint32_t out=UINT32_MAX;
 assert(iwl8265_init_rx_stage(&q)&&!iwl8265_init_rx_stage(&q));
 assert(iwl8265_init_rx_publish(&q,&out)&&out==expected&&!iwl8265_init_rx_publish(&q,&out));
 for(unsigned i=0;i<IWL_RX_SLOTS;i++)
  assert(r32(rx+i*4)==(i<expected?(RX_BUS+(i+1ull)*IWL_RX_PAGE)>>8:0));
}
static int open_cmd(void){
 return iwl8265_init_rx_open_commands(&q,&c,&profile,SCD,SCD-0x1000,SCD+0x1000,&buf);
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*f=fopen(argv[1],"rb");assert(f&&fread(fw,1,sizeof fw,f)==sizeof fw&&fgetc(f)==EOF);
  fclose(f);assert(iwl8265_read_profile(fw,sizeof fw,&profile));
 }
 assert(!iwl8265_init_rx_prepare(&q,rx,sizeof rx,(1ull<<36)-4096));
 assert(!iwl8265_init_rx_prepare(&q,rx,sizeof rx-1,RX_BUS));
 start();publish(8);
 finish(page(0));alive(page(1));
 close_at(1);assert(open_cmd()==0&&q.next==1);
 close_at(2);assert(open_cmd()==1&&q.command==&c&&c.state==IWL_CMD_IDLE&&q.next==2);
 assert(open_cmd()==-1&&q.valid); /* Never bind twice or reset the host queue. */
 const unsigned sections[]={1,1,3,4,10,11,12},bytes[]={2048,0,104,0,22,0,32};
 unsigned cursor=2;
 for(unsigned j=0;j<7;j++){
  if(q.posted<cursor+3)publish(q.posted+8);
  assert(iwl8265_command_stage(&c));
  const uint8_t*cmd=tx+IWL_CMD_RING_BYTES+j*IWL_CMD_STRIDE;
  assert(r16(cmd+6)==sections[j]&&r16(cmd+8)==(j==1?2048u:0u));
  uint32_t doorbell=0;
  assert(iwl8265_command_post(&c,&doorbell)&&doorbell==j+1);
  /* These are three real-format buffer snapshots: unrelated message,
     stale command reply, correct command reply. The status producer
     publishes only an initial subset despite the data being present. */
  uint8_t*notice=page(cursor);
  w32(notice,4);notice[4]=0x68;notice[7]=0x80;finish(notice+64);
  uint8_t*stale=page(cursor+1);
  response(stale,cmd,bytes[j],bytes[j]?0:1);stale[6]=(uint8_t)(j-1u);
  response(page(cursor+2),cmd,bytes[j],bytes[j]?0:1);
  close_at(cursor+2);
  assert(iwl8265_init_rx_drain(&q)==IWL_NVM_IGNORE&&c.state==IWL_CMD_PENDING);
  assert(iwl8265_init_rx_drain(&q)==IWL_NVM_IGNORE&&q.next==cursor+2);
  cursor+=3;close_at(cursor);
  assert(iwl8265_init_rx_drain(&q)==(j==6?IWL_NVM_COMPLETE:IWL_NVM_ACCEPTED));
 }
 assert(cursor==23&&q.posted==24&&q.next==23&&c.nvm.used==2206&&c.state==IWL_CMD_DONE);
 assert(!iwl8265_init_rx_stage(&q)&&q.valid);
 for(size_t i=0;i<c.nvm.used;i++)assert(nvm[i]==0x4d);
 for(size_t i=c.nvm.used;i<sizeof nvm;i++)assert(nvm[i]==0x5a);
 assert(r32(rx)==(RX_BUS+4096)>>8&&r32(page(1)+48)==SCD); /* no reuse */
 close_at(22);assert(iwl8265_init_rx_drain(&q)==IWL_NVM_ERROR&&!q.valid&&c.state==IWL_CMD_FAILED);

 start();assert(iwl8265_init_rx_stage(&q));rx[7*4]^=1;
 uint32_t ptr=UINT32_MAX;
 assert(!iwl8265_init_rx_publish(&q,&ptr)&&ptr==UINT32_MAX&&!q.valid);
 start();assert(iwl8265_init_rx_stage(&q));
 assert(!iwl8265_init_rx_publish(&q,(uint32_t*)(void*)rx)&&!q.valid&&r32(rx)==(RX_BUS+4096)>>8);
 start();publish(8);close_at(9);assert(open_cmd()==-1&&!q.valid);
 start();publish(8);alive(page(0));close_at(1);buf.tx_bus=RX_BUS+IWL_RX_PAGE;
 assert(open_cmd()==-1&&!q.valid);
 buf.tx_bus=TX_BUS;
 start();publish(8);alive(page(0));close_at(1);page(0)[10]=1;
 assert(open_cmd()==-1&&!q.valid);
 start();
 for(unsigned at=0;at<IWL_INIT_RX_PAGES;at+=IWL_RX_POST){
  publish(at+IWL_RX_POST);
  for(unsigned i=at;i<at+IWL_RX_POST;i++)finish(page(i));
  close_at(at+IWL_RX_POST);assert(open_cmd()==0);
 }
 assert(q.posted==IWL_INIT_RX_PAGES&&q.next==IWL_INIT_RX_PAGES&&!iwl8265_init_rx_stage(&q));
 assert(r32(rx)==(RX_BUS+4096)>>8&&r32(rx+4*IWL_INIT_RX_PAGES)==0);
 puts("PASS: modeled INIT ALIVE and seven NVM replies across three fresh DMA receive batches; reject unpublished, stale, aliased, and corrupt state");
}
