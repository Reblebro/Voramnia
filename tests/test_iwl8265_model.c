#include "iwl8265_model.h"
#include "iwl8265_link.h"
#include "iwl8265_fh_transport.h"
#include "iwl8265_boot_core.h"
#include "iwl8265_command.h"
#include "iwl8265_init_rx.h"
#include "iwl8265_join_transport.h"
#include "iwl8265_fw_profile.h"
#include "iwl8265_scan.h"
#include "dmar_guard.h"
#include "wifi_credentials.h"
#include "wifi_join_fixture.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RX_BUS UINT64_C(0xe30000000)
#define TX_BUS UINT64_C(0xe20000000)
#define BC_BUS UINT64_C(0xe40000000)
#define STAGE_BUS UINT64_C(0xe50000000)
#define WARM_BUS UINT64_C(0x18000000)
#define PHY_SKU 0x00330018u
#define EPOCH UINT64_C(0x5a5a)
#define SCD_SRAM 0x804000u
#define SRAM_LO 0x40000u
#define SRAM_HI 0x900000u

static _Alignas(4096) uint8_t rxmem[IWL_INIT_RX_BYTES];
static _Alignas(4096) uint8_t txmem[IWL_CMD_RT_BYTES];
static _Alignas(4096) uint8_t bcmem[IWL_CMD_BC_BYTES];
static _Alignas(4096) uint8_t stage[IWL8265_CHUNK_MAX];
static uint8_t nvm[IWL_NVM_LIMIT];

static struct iwl8265_model m;
static struct iwl8265_link link;
static struct iwl8265_fh fh;
static struct iwl8265_rx_io rxio;
static struct iwl8265_link_io lio;
static struct iwl8265_fh_io fhio;
static uint64_t wait_deadline;
static unsigned saw_irq_asserted;

static unsigned dmar_enabled, dmar_gsts;

static uint32_t get32(const uint8_t*p){
 return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static unsigned get16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void put16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t*p,uint32_t v){put16(p,v&65535u);put16(p+2,v>>16);}
static void put16be(uint8_t*p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}

static int link_enter(void*ctx){assert(ctx==&m);return iwl8265_link_enter(&link);}
static int link_leave(void*ctx){assert(ctx==&m);return iwl8265_link_leave(&link);}
static int link_prph_read(void*ctx,uint32_t a,uint32_t*v){
 assert(ctx==&m);return iwl8265_link_prph_read(&link,a,v);
}
static int link_prph_write(void*ctx,uint32_t a,uint32_t v){
 assert(ctx==&m);return iwl8265_link_prph_write(&link,a,v);
}
static int link_bus_off(void*ctx){assert(ctx==&m);return iwl8265_link_bus_off(&link);}
static int link_release(void*ctx){assert(ctx==&m);return iwl8265_link_release(&link);}
static int wait_rx(void*ctx,unsigned us){
 assert(ctx==&m);iwl8265_model_tick(&m,us);return 1;
}
static int wait_begin(void*ctx,unsigned us){
 assert(ctx==&m);
 wait_deadline=m.time_us+us;
 return 1;
}
static enum iwl_wait_state wait_poll(void*ctx,int force){
 (void)force;assert(ctx==&m);
 if(iwl8265_model_irq_asserted(&m))saw_irq_asserted=1;
 return m.time_us>=wait_deadline?IWL_WAIT_TIMEOUT:IWL_WAIT_READY;
}
static int dmar_read(void*ctx,uint64_t unit,unsigned reg,uint32_t*out){
 (void)ctx;
 if(unit!=0xfed90000ull)return 0;
 if(reg==0){*out=0x10;return 1;}
 if(reg==8){*out=0;return 1;}
 if(reg==0x1c){*out=dmar_gsts;return 1;}
 if(reg==0x64){*out=0;return 1;}
 return 0;
}
static int dma_allowed(void*ctx){
 assert(ctx==&m);
 if(!iwl8265_model_dma_policy(ctx))return 0;
 if(dmar_enabled){
  struct dmar_guard g;
  memset(&g,0,sizeof g);
  g.valid=1;g.units=1;g.regs[0]=0xfed90000ull;g.segment0_covered=1;
  if(dmar_guard_identity(&g,dmar_read,0)!=DMAR_IDENTITY)return 0;
 }
 return 1;
}
static int rx_clock(void*ctx){
 assert(ctx==&m);
 return iwl8265_model_mmio_write8(&m,4,0x40);
}

static void model_reset_only(void){
 iwl8265_model_init(&m);
 memset(rxmem,0,sizeof rxmem);
 memset(txmem,0,sizeof txmem);
 memset(bcmem,0,sizeof bcmem);
 memset(stage,0,sizeof stage);
 memset(nvm,0,sizeof nvm);
 memset(&link,0,sizeof link);
 memset(&fh,0,sizeof fh);
 assert(iwl8265_model_map_dma(&m,rxmem,RX_BUS,sizeof rxmem,IWL8265_MODEL_DMA_RX));
 assert(iwl8265_model_map_dma(&m,txmem,TX_BUS,sizeof txmem,IWL8265_MODEL_DMA_TX));
 assert(iwl8265_model_map_dma(&m,bcmem,BC_BUS,sizeof bcmem,IWL8265_MODEL_DMA_BC));
 assert(iwl8265_model_map_dma(&m,stage,STAGE_BUS,sizeof stage,IWL8265_MODEL_DMA_STAGE));
 rxio=(struct iwl8265_rx_io){&m,IWL8265_MODEL_BAR_BYTES,iwl8265_model_rx_read,
  iwl8265_model_rx_write,wait_rx,iwl8265_model_rx_publish};
 lio=(struct iwl8265_link_io){rxio,iwl8265_model_command,iwl8265_model_change,
  dma_allowed,iwl8265_model_contain};
 fhio=(struct iwl8265_fh_io){rxio,link_enter,link_leave,link_prph_read,
  link_prph_write,link_bus_off,link_release,{wait_begin,wait_poll}};
 fh=(struct iwl8265_fh){.io=&fhio,.staging_bus=STAGE_BUS,.firmware_phase=IWL8265_INIT};
 m.link=&link;
 dmar_enabled=0;dmar_gsts=0;saw_irq_asserted=0;
}

static struct iwl8265_init_rx fixture_rx;
static struct iwl8265_rx_layout fixture_layout;

static void fixture_start_rx(void){
 model_reset_only();
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 uint32_t index=0;
 assert(iwl8265_init_rx_publish(&fixture_rx,&index)&&index==8);
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_fh_prime_receive(&fh,&fixture_layout));
 link.stage=IWL_LINK_RX_POINTERS;
 assert(iwl8265_link_arm(&link,WARM_BUS));
 assert(iwl8265_fh_activate_receive(&fh,&fixture_layout,rx_clock));
 assert(iwl8265_fh_release_cpu(&fh));
 m.require_uploads=1;m.required_uploads=1;m.auto_alive=1;m.service_latency_us=20;
 assert(m.regs[0x00c/4]==(1u<<27));
}

static int synthetic_upload(const void*data,size_t len,uint32_t destination){
 assert(len&&len<=sizeof stage);
 memcpy(stage,data,len);
 struct iwl8265_chunk c={.destination=destination,.length=(uint32_t)len,
  .ticket=1,.cpu=1,.section_done=1,.extended=0};
 struct iwl8265_fh_write writes[IWL8265_FH_WRITES];
 assert(iwl8265_upload_fh(&c,STAGE_BUS,writes));
 uint32_t ack=0;
 saw_irq_asserted=0;
 const int ok=iwl8265_fh_transfer(&fh,&c,writes,&ack);
 return ok&&ack==1;
}

static const uint8_t upload_pattern[64]={
 0x5a,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff,
 0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x10,
 0xc3,0x3c,0xa5,0x5a,0x0f,0xf0,0x69,0x96,0xde,0xad,0xbe,0xef,0xca,0xfe,0xba,0xbe,
 0x10,0x20,0x30,0x40,0x50,0x60,0x70,0x80,0x90,0xa0,0xb0,0xc0,0xd0,0xe0,0xf0,0x07
};

struct queue_set {
 struct iwl8265_command cmd;
 struct iwl8265_cmd_bus bus;
 struct iwl8265_cmd_hw hw;
 struct iwl8265_cmd_bar bar;
};
struct scd_reader {struct iwl8265_cmd_bar *bar;};
static int read_live_scd(void*ctx,uint32_t*out){
 struct scd_reader*r=ctx;uint32_t v=0;
 if(iwl8265_cmd_bar_read_scheduler(r->bar,EPOCH,&v)!=1)return 0;
 *out=v;return 1;
}

static void open_queue(struct queue_set *qs,int runtime){
 fixture_start_rx();
 memset(nvm,0,sizeof nvm);
 assert(synthetic_upload(upload_pattern,sizeof upload_pattern,0x404000));
 assert(m.alive_sent&&m.rx_closed==1);
 assert(iwl8265_model_rx_ring_valid(&m,8));
 m.epoch=EPOCH;m.epoch_valid=1;
 iwl8265_model_cmd_bar(&m,&qs->bar);
 struct scd_reader reader={&qs->bar};
 struct iwl8265_init_command_buffers cb;
 struct iwl8265_fw_profile profile;
 if(runtime){
  profile=(struct iwl8265_fw_profile){.phy_sku=PHY_SKU,.dqa=1,
   .nvm_version=3,.command_queue=0,.paging_abi=1};
  cb=(struct iwl8265_init_command_buffers){txmem,0,IWL_CMD_RT_BYTES,0,TX_BUS};
  assert(iwl8265_init_rx_open_runtime(&fixture_rx,&qs->cmd,&profile,SRAM_LO,
   SRAM_HI,&cb,read_live_scd,&reader));
 }else{
  profile=(struct iwl8265_fw_profile){.phy_sku=PHY_SKU,.dqa=1,
   .nvm_version=3,.command_queue=0};
  cb=(struct iwl8265_init_command_buffers){txmem,nvm,IWL_CMD_ARENA_BYTES,
   IWL_NVM_LIMIT,TX_BUS};
  assert(iwl8265_init_rx_open_live_commands(&fixture_rx,&qs->cmd,&profile,
   SRAM_LO,SRAM_HI,&cb,read_live_scd,&reader));
 }
 assert(qs->cmd.state==IWL_CMD_IDLE);
 assert(fixture_rx.next==1&&fixture_rx.posted==8);
 assert(iwl8265_cmd_bus_bind(&qs->bus,&qs->bar,EPOCH,SCD_SRAM,SRAM_LO,SRAM_HI));
 assert(iwl8265_cmd_hw_open(&qs->hw,&qs->bus.io,&fixture_rx,EPOCH,bcmem,
  IWL_CMD_BC_BYTES,BC_BUS));
 assert(qs->hw.phase==IWL_CMD_HW_ACTIVE);
}

static struct iwl8265_cmd_hw *init_queue_open(struct queue_set *qs){
 open_queue(qs,0);
 uint32_t v=0;
 assert(iwl8265_model_prph_get(&m,0xa02c10,&v)&&v==0x80);
 assert(iwl8265_model_prph_get(&m,0xa02e54,&v)&&v==1);
 assert(iwl8265_model_prph_get(&m,0xa02c08,&v)&&v==(uint32_t)(BC_BUS>>10));
 assert(iwl8265_model_prph_get(&m,0xa02c00,&v)&&v==SCD_SRAM);
 assert(iwl8265_model_prph_get(&m,0xa02c14,&v)&&v==0);
 assert(m.regs[0x19d0/4]==(uint32_t)(TX_BUS>>8));
 assert(m.regs[0x1de0/4]==0x80000008u);
 uint8_t any=0;
 for(size_t i=0;i<sizeof bcmem;i++)any|=bcmem[i];
 assert(!any);
 size_t off=0x68000u+0x4600u;
 assert(get32(m.sram+off)==0&&get32(m.sram+off+4)==0x00400040u);
 return &qs->hw;
}

static void run_nvm_commands(struct queue_set *qs,struct iwl8265_scan_board *board){
 static const unsigned kinds[]={1,3,3,4,10,11,12};
 static const unsigned offsets[]={0,0,2048,0,0,0,0};
 static const unsigned expected_len[]={152,40,52,16,152,80,80,16};
 (void)expected_len;
 for(unsigned i=0;i<7;i++){
  assert(qs->cmd.state==IWL_CMD_IDLE);
  assert(qs->cmd.producer==i);
  assert(iwl8265_cmd_hw_issue(&qs->hw));
  assert(qs->cmd.state==IWL_CMD_PENDING);
  assert(m.tx_count==i+1);
  const struct iwl8265_model_tx*t=&m.tx[i];
  assert(t->queue==0&&t->slot==i&&t->kick==i+1);
  assert(t->ring_bus==TX_BUS&&t->tfd_bus==TX_BUS+i*IWL_CMD_TFD_BYTES);
  assert(t->data_bus==TX_BUS+IWL_CMD_RING_BYTES+i*IWL_CMD_STRIDE);
  assert(t->length==IWL_NVM_WIRE);
  assert(t->data[0]==0x88&&t->data[1]==0);
  assert(get16(t->data+2)==i);
  assert(t->data[4]==0&&t->data[5]==0);
  assert(get16(t->data+6)==kinds[i]);
  assert(get16(t->data+8)==offsets[i]);
  assert(get16(t->data+10)==2048);
  const enum iwl_nvm_result r=iwl8265_cmd_hw_poll(&qs->hw);
  if(i<6){
   assert(r==IWL_NVM_ACCEPTED);
   assert(qs->cmd.state==IWL_CMD_IDLE);
  }else{
   assert(r==IWL_NVM_COMPLETE);
   assert(qs->cmd.state==IWL_CMD_DONE);
  }
 }
 assert(m.tx_count==7&&m.command_count==7&&m.command_replies==7);
 assert(m.join_tx_count==0);
 assert(m.rx_closed==8&&fixture_rx.next==8&&fixture_rx.posted==16);
 assert(get16(rxmem+IWL_RX_STATUS)==8);
 assert(iwl8265_model_rx_ring_valid(&m,16));
 assert(board&&iwl8265_scan_board_read(&qs->cmd.nvm,board));
 assert(board->nvm_version==0xe39u);
 assert(board->rx20==1ull);
 assert(board->bands==3);
 assert(board->lar==1);
 assert(board->tx_ant==3&&board->rx_ant==3);
 assert(qs->cmd.nvm.used==2610);
 assert(qs->cmd.nvm.complete&&!qs->cmd.nvm.failed&&!qs->cmd.nvm.pending);
 assert(m.last_command_kind==12&&m.last_nvm_count==8);
}

/* Build the firmware MPDU wrapper expected by iwl8265_join_rx_frame. */
static size_t fw_mpdu(uint8_t*out,const uint8_t*frame,size_t flen,uint32_t status){
 out[0]=0xc1;out[1]=0;out[2]=0;out[3]=0x80;
 put16(out+4,(unsigned)flen);put16(out+6,0);
 memcpy(out+8,frame,flen);
 put32(out+8+flen,status);
 return 8+flen+4;
}
static void push_mpdu(const uint8_t*frame,size_t flen,uint32_t status){
 uint8_t packet[4096];
 assert(flen+12<=sizeof packet);
 const size_t n=fw_mpdu(packet,frame,flen,status);
 assert(iwl8265_model_push_mpdu(&m,packet,n));
}
static void push_data(const uint8_t*bssid,const uint8_t*sta,uint16_t ethertype,
                      const void*payload,size_t plen,int encrypted){
 uint8_t frame[2300];
 const int n=wifi_dot11_wrap(frame,sizeof frame,bssid,sta,1,ethertype,payload,plen);
 assert(n>0);
 if(encrypted)frame[1]|=0x40;
 const uint32_t status=encrypted?(3u|(1u<<3)|(1u<<5)|(1u<<6)|(2u<<8)|(1u<<11)):3u;
 push_mpdu(frame,(size_t)n,status);
}
static size_t dhcp_msg(uint8_t*out,unsigned type,uint32_t xid,uint32_t yiaddr,
 uint32_t server,uint32_t mask,uint32_t router,uint32_t dns,uint32_t lease,
 const uint8_t mac[6]){
 memset(out,0,300);
 out[0]=2;out[1]=1;out[2]=6;out[3]=0;
 out[4]=(uint8_t)(xid>>24);out[5]=(uint8_t)(xid>>16);
 out[6]=(uint8_t)(xid>>8);out[7]=(uint8_t)xid;
 out[10]=0x80;
 out[16]=(uint8_t)(yiaddr>>24);out[17]=(uint8_t)(yiaddr>>16);
 out[18]=(uint8_t)(yiaddr>>8);out[19]=(uint8_t)yiaddr;
 memcpy(out+28,mac,6);
 out[236]=99;out[237]=130;out[238]=83;out[239]=99;
 size_t at=240;
 const uint32_t vals[]={yiaddr,server,mask,router,dns,lease};
 const uint8_t opts[]={50,54,1,3,6,51};
 for(unsigned i=0;i<6;i++){
  if(i==0&&type!=2&&type!=5)continue;
  out[at++]=opts[i];out[at++]=4;
  out[at++]=(uint8_t)(vals[i]>>24);out[at++]=(uint8_t)(vals[i]>>16);
  out[at++]=(uint8_t)(vals[i]>>8);out[at++]=(uint8_t)vals[i];
 }
 out[at++]=53;out[at++]=1;out[at++]=(uint8_t)type;
 out[at++]=255;
 return at;
}
static size_t dns_answer(uint8_t*out,size_t cap,uint16_t txid,const char*host,uint32_t ip){
 memset(out,0,cap);
 out[0]=(uint8_t)(txid>>8);out[1]=(uint8_t)txid;
 out[2]=0x81;out[3]=0x80;out[4]=0;out[5]=1;out[6]=0;out[7]=1;
 size_t at=12,n=0;
 while(host[n]){
  const size_t start=n;
  while(host[n]&&host[n]!='.')n++;
  const size_t l=n-start;
  assert(l&&l<=63&&at+1+l<cap);
  out[at++]=(uint8_t)l;
  memcpy(out+at,host+start,l);at+=l;
  if(host[n]=='.')n++;
 }
 out[at++]=0;
 out[at++]=0;out[at++]=1;out[at++]=0;out[at++]=1;
 out[at++]=0xc0;out[at++]=0x0c;
 out[at++]=0;out[at++]=1;out[at++]=0;out[at++]=1;
 out[at++]=0;out[at++]=0;out[at++]=0;out[at++]=60;
 out[at++]=0;out[at++]=4;
 out[at++]=(uint8_t)(ip>>24);out[at++]=(uint8_t)(ip>>16);
 out[at++]=(uint8_t)(ip>>8);out[at++]=(uint8_t)ip;
 return at;
}
static void inject_join_reply(struct iwl8265_join_transport*j,unsigned*dhcp_replies){
 switch(j->step){
 case IWL_JOIN_AUTH_WAIT:
  push_mpdu(FIX_AUTH_RESP,sizeof FIX_AUTH_RESP,3);break;
 case IWL_JOIN_ASSOC_WAIT:
  push_mpdu(FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP,3);break;
 case IWL_JOIN_EAPOL1_WAIT:
  push_data(j->bssid,j->sta,0x888e,FIX_MSG1,sizeof FIX_MSG1,0);break;
 case IWL_JOIN_EAPOL3_WAIT:
  push_data(j->bssid,j->sta,0x888e,FIX_MSG3,sizeof FIX_MSG3,0);break;
 case IWL_JOIN_DHCP_WAIT: {
  uint8_t payload[300],ip[800];
  const unsigned type=*dhcp_replies?5:2;
  (*dhcp_replies)++;
  const size_t plen=dhcp_msg(payload,type,j->dhcp.xid,
   wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),wifi_ip4(255,255,255,0),
   wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,j->sta);
  const int ilen=wifi_net_udp4_build(ip,sizeof ip,0x1234,wifi_ip4(192,168,50,1),
   0xffffffffu,67,68,payload,plen);
  assert(ilen>0);
  push_data(j->bssid,j->sta,0x0800,ip,(size_t)ilen,1);
  break;
 }
 case IWL_JOIN_DNS_WAIT: {
  uint8_t dns[256],ip[512];
  const size_t dlen=dns_answer(dns,sizeof dns,j->dns.txid,"example.com",
   wifi_ip4(93,184,216,34));
  const int ilen=wifi_net_udp4_build(ip,sizeof ip,0x2345,j->dhcp.lease.dns[0],
   j->dhcp.lease.address,53,53000,dns,dlen);
  assert(ilen>0);
  push_data(j->bssid,j->sta,0x0800,ip,(size_t)ilen,1);
  break;
 }
 case IWL_JOIN_ICMP_WAIT: {
  uint8_t ip[128];
  memset(ip,0,sizeof ip);
  const size_t ilen=16,total=20+ilen;
  ip[0]=0x45;ip[2]=(uint8_t)(total>>8);ip[3]=(uint8_t)total;
  put16be(ip+4,0x4040);put16be(ip+6,0x4000);ip[8]=64;ip[9]=1;
  ip[12]=(uint8_t)(j->dhcp.lease.gateway>>24);
  ip[13]=(uint8_t)(j->dhcp.lease.gateway>>16);
  ip[14]=(uint8_t)(j->dhcp.lease.gateway>>8);
  ip[15]=(uint8_t)j->dhcp.lease.gateway;
  ip[16]=(uint8_t)(j->dhcp.lease.address>>24);
  ip[17]=(uint8_t)(j->dhcp.lease.address>>16);
  ip[18]=(uint8_t)(j->dhcp.lease.address>>8);
  ip[19]=(uint8_t)j->dhcp.lease.address;
  put16be(ip+10,wifi_net_checksum(ip,20));
  uint8_t*ic=ip+20;
  ic[0]=0;ic[1]=0;put16be(ic+4,0x564f);put16be(ic+6,1);
  memcpy(ic+8,"VORAMNIA",8);
  put16be(ic+2,wifi_net_checksum(ic,ilen));
  push_data(j->bssid,j->sta,0x0800,ip,total,1);
  break;
 }
 default:assert(0);
 }
}

static void test_pci_and_register_guards(void){
 model_reset_only();
 assert(iwl8265_model_cfg_read(&m,2,3,0,0)==0x24fd8086u);
 assert(iwl8265_model_cfg_read(&m,2,3,0,8)==0x02800078u);
 assert(iwl8265_model_cfg_read(&m,2,3,0,0x10)==0xd0000000u);
 assert(iwl8265_model_cfg_read(&m,2,3,0,0x34)==0x40);
 assert(iwl8265_model_cfg_read(&m,3,3,0,0)==UINT32_MAX);
 uint16_t word=0;
 assert(iwl8265_model_command(&m,&word)&&word==0x0002);
 assert(!iwl8265_model_pci_change(&m,0x0002,0x0003)); /* no I/O */
 assert(!iwl8265_model_pci_change(&m,0x0002,0x0006)); /* BME needs MEM+INTX_DIS */
 assert(iwl8265_model_command(&m,&word)&&word==0x0002);
 uint32_t v=0;
 assert(iwl8265_model_mmio_read(&m,0x28,&v)&&v==0x235);
 assert(!iwl8265_model_mmio_read(&m,0x1c00,&v));
 assert(m.guard_failures==1);
 assert(iwl8265_model_prph_get(&m,0xa02c00,&v)&&v==SCD_SRAM);
 model_reset_only();
 iwl8265_model_set_rf_kill(&m,1);
 assert(iwl8265_model_mmio_read(&m,0x24,&v)&&(v&(1u<<27))==0);
 iwl8265_model_set_rf_kill(&m,0);
 assert(iwl8265_model_mmio_read(&m,0x24,&v)&&(v&(1u<<27))!=0);
 /* Direct model DMA-map checks reject alignment, range, size and overlap. */
 iwl8265_model_init(&m);
 _Alignas(4096) static uint8_t probe[8192];
 assert(iwl8265_model_map_dma(&m,rxmem,RX_BUS,4096,IWL8265_MODEL_DMA_RX));
 assert(!iwl8265_model_map_dma(&m,probe+1,0x10000000,8192,IWL8265_MODEL_DMA_TX));
 assert(!iwl8265_model_map_dma(&m,probe,0x10000001,8192,IWL8265_MODEL_DMA_TX));
 assert(!iwl8265_model_map_dma(&m,probe,0x10000000,0,IWL8265_MODEL_DMA_TX));
 assert(!iwl8265_model_map_dma(&m,probe,(1ull<<36),4096,IWL8265_MODEL_DMA_TX));
 assert(!iwl8265_model_map_dma(&m,probe,RX_BUS,4096,IWL8265_MODEL_DMA_TX));
 assert(iwl8265_model_dma_ptr(&m,RX_BUS,4096)==rxmem);
 assert(!iwl8265_model_dma_ptr(&m,RX_BUS+4096,1));
 assert(iwl8265_model_map_dma(&m,probe,0x10000000,8192,IWL8265_MODEL_DMA_TX));
 assert(!iwl8265_model_map_dma(&m,probe+4096,0x20000000,4096,IWL8265_MODEL_DMA_BC));
 assert(!iwl8265_model_map_dma(&m,rxmem,0x10001000,4096,IWL8265_MODEL_DMA_BC));
}

static void test_sw_reset_and_rf(void){
 model_reset_only();
 assert(iwl8265_model_pci_change(&m,0x0002,0x0402));
 assert(iwl8265_model_pci_change(&m,0x0402,0x0406));
 assert(m.pci_command==0x0406&&m.pci_changes==2&&m.bme_enables==1);
 assert(iwl8265_model_mmio_write(&m,0x24,1|8|(1u<<27)));
 assert(iwl8265_model_mmio_write(&m,0x1c00,0x80801114u));
 assert(iwl8265_model_mmio_write(&m,0x197c,0x12345));
 assert(iwl8265_model_mmio_write(&m,0x00c,1u<<27));
 assert(iwl8265_model_mmio_write(&m,0x444,0x03002c10u));
 assert(iwl8265_model_mmio_write(&m,0x44c,0x80));
 assert(iwl8265_model_mmio_write(&m,0x410,0x804600));
 assert(iwl8265_model_mmio_write(&m,0x418,0xdeadbeef));
 assert(m.prph[(0xa02c10-0xa02c00)/4]==0x80);
 size_t off=0x68000u+0x4600u;
 assert(get32(m.sram+off)==0xdeadbeef);
 const unsigned before_reset=m.reset_count;
 iwl8265_model_sw_reset(&m);
 assert(m.reset_count==before_reset+1);
 assert(m.pci_command==0x0406);
 assert(m.cfg[4]==IWL8265_MODEL_BAR_BASE);
 assert(m.regs[0x28/4]==0x235);
 assert(m.regs[0x1c00/4]==0&&m.rx_config==0);
 assert((m.regs[0x1c44/4]&(1u<<24))!=0&&m.rx_status==(1u<<24));
 assert(m.regs[0x00c/4]==0&&m.regs[0x008/4]==0);
 assert(m.regs[0x197c/4]==0x01f00000u);
 assert(m.regs[0x1de0/4]==0);
 assert(m.prph[(0xa02c10-0xa02c00)/4]==0);
 assert(get32(m.sram+off)==0);
 uint32_t sram=0;
 assert(iwl8265_model_prph_get(&m,0xa02c00,&sram)&&sram==SCD_SRAM);
 iwl8265_model_hard_reset(&m);
 assert(m.pci_command==0x0002);
 assert(m.pci_changes==0&&m.bme_enables==0);
 assert((m.cfg[1]&0xffffu)==0x0002);
 /* RF-kill preflight refuses before BME and releases cleanly. */
 model_reset_only();
 iwl8265_model_set_rf_kill(&m,1);
 assert(!iwl8265_link_prepare(&link,&lio,PHY_SKU));
 assert(link.stage==IWL_LINK_RF_BLOCKED&&!link.armed&&m.bme_enables==0);
 assert(m.pci_command==0x0402);
 assert(iwl8265_link_release(&link));
 assert(m.pci_command==0x0002);
 assert(m.faults==0);
 model_reset_only();
 iwl8265_model_set_rf_kill(&m,1);
 iwl8265_model_set_rf_kill(&m,0);
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 assert(iwl8265_link_release(&link));
 assert(m.pci_command==0x0002);
}

static void test_rx_pointer_failure(void){
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 uint32_t index=0;
 assert(iwl8265_init_rx_publish(&fixture_rx,&index)&&index==8);
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 iwl8265_model_set_leftover_rx(&m,0);
 iwl8265_model_clear_log(&m);
 link.stage=IWL_LINK_RX_POINTERS;
 assert(iwl8265_fh_prime_receive(&fh,&fixture_layout));
 assert(!link.held);
 assert(m.pci_command==0x0402&&m.bme_enables==0);
 static const uint32_t want_regs[7]={0x1c00,0x1c08,0x1c10,0x1bcc,0x1bc8,0x1bc4,0x1bc0};
 static const uint32_t want_vals[7]={0,0,0,0,0,RX_BUS>>8,(RX_BUS+IWL_RX_STATUS)>>4};
 unsigned seen=0;
 for(unsigned i=0;i<m.log_count;i++){
  const uint32_t reg=m.log[i].reg;
  if(reg==0x1bc0||reg==0x1bc4||reg==0x1bc8||reg==0x1bcc||reg==0x1c00||
     reg==0x1c08||reg==0x1c10){
   assert(seen<7);
   assert(reg==want_regs[seen]&&m.log[i].value==want_vals[seen]);
   seen++;
  }
 }
 assert(seen==7);
 assert(m.rx_descriptor_reg==(uint32_t)(RX_BUS>>8));
 assert(m.rx_status_reg==(uint32_t)((RX_BUS+IWL_RX_STATUS)>>4));
 assert(m.regs[0x1bc4/4]==m.rx_descriptor_reg);
 assert(m.regs[0x1bc0/4]==m.rx_status_reg);
 assert(m.regs[0x1bc8/4]==0&&m.rx_posted==0);
 assert(m.rx_config==0&&m.rx_stops==1&&m.rx_pointer_writes==6);
 assert(m.rx_config_creations==0);
 assert(m.faults==0&&m.guard_failures==0);
 /* A broken driver that writes a pointer before stopping is rejected. */
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_link_enter(&link));
 iwl8265_model_set_leftover_rx(&m,0);
 iwl8265_model_clear_log(&m);
 assert(!iwl8265_model_mmio_write(&m,0x1bc4,(uint32_t)(RX_BUS>>8)));
 assert(m.faults&IWL8265_MODEL_FAULT_RX_POINTER_ORDER);
 assert(m.rx_descriptor_reg==0&&m.regs[0x1bc4/4]==0);
 assert(iwl8265_model_mmio_write(&m,0x1c00,0));
 assert(iwl8265_model_mmio_write(&m,0x1bc4,(uint32_t)(RX_BUS>>8)));
 assert(m.rx_descriptor_reg==(uint32_t)(RX_BUS>>8));
 assert(iwl8265_link_leave(&link));
 assert(iwl8265_link_release(&link));
 /* A receiver that never reports idle fails before any pointer write. */
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 assert(iwl8265_init_rx_publish(&fixture_rx,&index));
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 iwl8265_model_set_leftover_rx(&m,1);
 iwl8265_model_clear_log(&m);
 assert(!iwl8265_fh_prime_receive(&fh,&fixture_layout));
 assert(m.rx_pointer_writes==0);
 assert(m.rx_descriptor_reg==0&&m.rx_status_reg==0);
 assert(m.regs[0x1bc4/4]==0&&m.regs[0x1bc0/4]==0);
 unsigned config_stops=0;
 for(unsigned i=0;i<m.log_count;i++){
  const uint32_t reg=m.log[i].reg;
  assert(reg!=0x1bc0&&reg!=0x1bc4&&reg!=0x1bc8&&reg!=0x1bcc&&
         reg!=0x1c08&&reg!=0x1c10);
  if(reg==0x1c00&&m.log[i].value==0)config_stops++;
 }
 assert(config_stops==1);
 assert(m.rx_config==0&&(m.rx_status&(1u<<24))==0);
 assert(!link.held&&m.faults==0);
 assert(iwl8265_link_release(&link));
}

static void test_init_and_interrupts(void){
 struct queue_set qs;
 init_queue_open(&qs);
 assert(saw_irq_asserted==1);
 assert(m.irq_observations==1);
 assert(m.regs[0x008/4]==0&&m.regs[0x010/4]==0);
 assert(!iwl8265_model_irq_asserted(&m));
 assert(m.regs[0x00c/4]==(1u<<27));
 assert(m.upload_count==1);
 assert(m.last_upload_dest==0x404000u);
 assert(m.last_upload_length==sizeof upload_pattern);
 assert(m.last_upload_dma==STAGE_BUS);
 assert(m.uploads_pending==0);
 assert(!memcmp(m.sram+0x4000,upload_pattern,sizeof upload_pattern));
 assert(m.alive_sent&&m.rx_closed==1&&m.rx_pages_written==1);
 assert(get16(rxmem+IWL_RX_STATUS)==1);
 assert(iwl8265_model_rx_ring_valid(&m,8));
 assert(m.regs[0x197c/4]==(uint32_t)(WARM_BUS>>4));
 assert((m.regs[0x024/4]&(1u<<27))!=0);
 uint32_t lmpm=0,rel=0;
 assert(iwl8265_model_prph_get(&m,0xa01ff8,&lmpm)&&lmpm==0);
 assert(iwl8265_model_prph_get(&m,0x300c,&rel)&&rel==(1u<<24));
 struct iwl8265_scan_board board={0};
 run_nvm_commands(&qs,&board);
 assert(iwl8265_cmd_hw_close(&qs.hw));
 assert(qs.hw.phase==IWL_CMD_HW_QUIET);
 uint32_t v=0;
 assert(iwl8265_model_prph_get(&m,0xa02c10,&v)&&v==0);
 assert(iwl8265_model_prph_get(&m,0xa02e54,&v)&&v==0);
 assert(iwl8265_model_prph_get(&m,0xa02d0c,&v)&&v==0x00080000u);
 assert(m.regs[0x1de0/4]==0&&m.regs[0x1d20/4]==0&&m.regs[0x1d60/4]==0);
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&link.stopped&&link.armed==0);
 assert(m.pci_command==0x0002);
 assert((m.cfg[1]&0xffffu)==0x0002);
 assert(m.regs[0x197c/4]==0x01f00000u);
 assert(m.regs[0x1c00/4]==0);
 assert(m.pci_contained==0&&!m.contained);
 assert(m.faults==0&&m.guard_failures==0);
}

static void test_timeout_and_bad_descriptors(void){
 /* Firmware upload timeout leaves the request pending and no ALIVE. */
 fixture_start_rx();
 m.uploads_stalled=1;
 assert(!synthetic_upload(upload_pattern,sizeof upload_pattern,0x404000));
 assert(fh.failed&&fh.phase==IWL_FH_NO_COMPLETION);
 assert(!m.alive_sent&&m.upload_count==0&&m.uploads_pending==1);
 assert(m.irq_observations==0&&m.time_us>=IWL_FW_CHUNK_US);
 assert(m.regs[0x008/4]==0&&m.regs[0x010/4]==0);
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&m.uploads_pending==0&&m.upload_count==0);
 assert(m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 assert(m.faults==0&&m.guard_failures==0);
 /* A bad RX ring descriptor on the first publish fails before any page. */
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 uint32_t index=0;
 assert(iwl8265_init_rx_publish(&fixture_rx,&index)&&index==8);
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 assert(iwl8265_fh_prime_receive(&fh,&fixture_layout));
 link.stage=IWL_LINK_RX_POINTERS;
 assert(iwl8265_link_arm(&link,WARM_BUS));
 put32(rxmem+3*4,0xdeadbeefu);
 iwl8265_model_clear_log(&m);
 assert(!iwl8265_fh_activate_receive(&fh,&fixture_layout,rx_clock));
 assert(m.faults&IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);
 assert(fh.failed&&!iwl8265_model_rx_ring_valid(&m,8));
 assert(m.rx_posted==0&&m.regs[0x1bc8/4]==0);
 assert(m.regs[0x1c00/4]==0x80801114u&&m.rx_config==0x80801114u);
 assert(m.rx_closed==0&&m.rx_pages_written==0);
 assert(!link.held);
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&m.pci_command==0x0002&&m.regs[0x1c00/4]==0);
 /* A bad TFD is rejected by the model and the abort contains BME only. */
 struct queue_set qs;
 init_queue_open(&qs);
 m.corrupt_tx_descriptor=1;
 const unsigned logs_before=m.log_count;
 assert(!iwl8265_cmd_hw_issue(&qs.hw));
 assert(qs.hw.phase==IWL_CMD_HW_FAILED&&qs.hw.contained==1);
 assert(m.faults&IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);
 assert(m.pci_command==0x0402&&(m.cfg[1]&0xffffu)==0x0402);
 assert(m.pci_contained==1&&m.contained==1&&m.epoch_valid==0);
 assert(link.stopped&&link.armed==0);
 assert((m.pci_command^0x0406u)==4u);
 assert(m.log_count>=logs_before);
 assert(!iwl8265_link_enter(&link)&&!iwl8265_link_release(&link));
 /* A dropped command reply times out at the poll layer and contains safely. */
 init_queue_open(&qs);
 m.drop_reply=1;
 assert(iwl8265_cmd_hw_issue(&qs.hw));
 assert(qs.cmd.state==IWL_CMD_PENDING&&qs.cmd.producer==1);
 assert(m.command_count==1&&m.command_replies==0);
 assert(m.rx_closed==1&&fixture_rx.next==1);
 assert(iwl8265_cmd_hw_poll(&qs.hw)==IWL_NVM_IGNORE);
 assert(qs.cmd.state==IWL_CMD_PENDING);
 const unsigned before_abort_log=m.log_count;
 iwl8265_cmd_hw_abort(&qs.hw);
 assert(qs.hw.phase==IWL_CMD_HW_FAILED&&qs.hw.contained==1);
 assert(m.pci_command==0x0402&&m.pci_contained==1&&m.contained==1);
 assert(link.stopped&&m.epoch_valid==0);
 assert(m.log_count==before_abort_log); /* containment writes no BAR registers */
}

static void test_dma_guard(void){
 /* Active DMAR refuses BME; identity mode allows it under a verified map. */
 model_reset_only();
 dmar_enabled=1;dmar_gsts=1u<<31;
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 link.stage=IWL_LINK_RX_POINTERS;
 assert(!iwl8265_link_arm(&link,WARM_BUS));
 assert(link.stage==IWL_LINK_DMA_POLICY);
 assert(m.pci_command==0x0402&&m.bme_enables==0&&!link.armed);
 assert(m.regs[0x197c/4]==(uint32_t)(WARM_BUS>>4));
 assert(iwl8265_link_release(&link));
 assert(m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 /* Model policy denial also refuses BME before the command change. */
 model_reset_only();
 m.allow_dma=0;
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 link.stage=IWL_LINK_RX_POINTERS;
 assert(!iwl8265_link_arm(&link,WARM_BUS));
 assert(m.pci_command==0x0402&&m.bme_enables==0);
 assert(iwl8265_link_release(&link));
 assert(m.pci_command==0x0002);
 /* Identity DMAR arms BME; emergency containment only clears BME. */
 model_reset_only();
 dmar_enabled=1;dmar_gsts=0;
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 link.stage=IWL_LINK_RX_POINTERS;
 assert(iwl8265_link_arm(&link,WARM_BUS));
 assert(m.pci_command==0x0406&&m.bme_enables==1&&link.armed);
 const unsigned logs=m.log_count;
 assert(iwl8265_link_emergency(&link));
 assert(m.pci_command==0x0402&&m.pci_contained==1&&(m.cfg[1]&0xffffu)==0x0402);
 assert(!link.armed&&link.stopped);
 assert(m.log_count==logs);
 assert(!iwl8265_link_enter(&link)&&!iwl8265_link_release(&link));
 /* Direct containment rejects malformed owner words. */
 iwl8265_model_init(&m);
 assert(!iwl8265_model_pci_contain(&m,0x0406,0x0400));
 assert(!iwl8265_model_pci_contain(&m,0x0406,0x0402));
 assert(!iwl8265_model_pci_contain(&m,0x0402,0x0406));
 assert(iwl8265_model_pci_change(&m,0x0002,0x0402));
 assert(iwl8265_model_pci_change(&m,0x0402,0x0406));
 assert(iwl8265_model_pci_contain(&m,0x0406,0x0402));
 assert(!iwl8265_model_pci_contain(&m,0x0402,0x0400));
}

static void test_reset_rf_and_radio_blocked_alive(void){
 /* SW reset and active RF-kill are covered in test_sw_reset_and_rf; here
    check the radio-blocked ALIVE status and refusal to open commands. */
 fixture_start_rx();
 m.alive_radio_blocked=1;
 assert(synthetic_upload(upload_pattern,sizeof upload_pattern,0x404000));
 assert(m.alive_sent&&m.rx_closed==1);
 struct iwl8265_rx_layout completed={fixture_layout.descriptor_reg,
  fixture_layout.status_reg,IWL_RX_POST,0};
 enum iwl8265_alive_state alive=IWL8265_ALIVE_INVALID;
 assert(iwl8265_rx_completed(&completed,rxmem,sizeof rxmem,&alive)==1);
 assert(alive==IWL8265_ALIVE_RADIO_BLOCKED&&completed.next==1);
 struct iwl8265_command tmpcmd;
 struct iwl8265_fw_profile profile={.phy_sku=PHY_SKU,.dqa=1,
  .nvm_version=3,.command_queue=0};
 struct iwl8265_init_command_buffers cb={txmem,nvm,IWL_CMD_ARENA_BYTES,
  IWL_NVM_LIMIT,TX_BUS};
 assert(iwl8265_init_rx_open_live_commands(&fixture_rx,&tmpcmd,&profile,
  SRAM_LO,SRAM_HI,&cb,read_live_scd,&(struct scd_reader){0})==-1);
 assert(!fixture_rx.valid);
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&m.pci_command==0x0002);
 assert(m.faults==0&&m.guard_failures==0);
}

static void test_join_and_tx_rx(void){
 struct queue_set qs;
 open_queue(&qs,1);
 assert(qs.cmd.runtime==1);
 assert(qs.cmd.stride==IWL_CMD_RT_STRIDE);
 assert(qs.cmd.arena_bytes==IWL_CMD_RT_BYTES);
 struct iwl8265_join_transport join;
 struct wifi_credentials cred;
 uint8_t dummy[256]={0};
 wifi_credentials_init(&cred);
 cred.ssid_len=(uint8_t)sizeof FIX_SSID;
 memcpy(cred.ssid,FIX_SSID,sizeof FIX_SSID);
 cred.pass_len=(uint8_t)sizeof FIX_PASS;
 memcpy(cred.pass,FIX_PASS,sizeof FIX_PASS);
 cred.field=WIFI_CRED_FIELD_READY;
 assert(iwl8265_join_begin(&join,&cred,FIX_BSSID,6,FIX_STA,FIX_SNONCE,3,3,EPOCH));
 qs.cmd.pager=(struct iwl8265_pager*)dummy;
 qs.cmd.cal=(struct iwl8265_calibration*)dummy;
 qs.cmd.join=&join;
 assert(iwl8265_cmd_hw_join_bind(&qs.hw,&join,stage,sizeof stage,STAGE_BUS));
 assert(qs.hw.join_ready&&qs.hw.join==&join);
 assert(m.regs[0x19e0/4]==(uint32_t)(STAGE_BUS>>8));
 assert(m.regs[0x19e4/4]==(uint32_t)((STAGE_BUS+IWL_JOIN_RING_BYTES)>>8));
 assert(m.regs[0x1d20/4]==0x80000008u&&m.regs[0x1d60/4]==0x80000008u);
 assert(join.step==IWL_JOIN_MAC_CTX);
 unsigned dhcp_replies=0;
 unsigned guard=0;
 while(join.step!=IWL_JOIN_DONE){
  assert(join.step!=IWL_JOIN_FAILED&&++guard<200);
  if(iwl8265_join_command_ready(&join)){
   if(qs.cmd.state==IWL_CMD_CAL_WAIT)qs.cmd.state=IWL_CMD_IDLE;
   assert(qs.cmd.state==IWL_CMD_IDLE);
   const unsigned slot=qs.cmd.producer;
   const unsigned before_records=m.tx_count;
   assert(iwl8265_cmd_hw_issue(&qs.hw));
   assert(qs.cmd.state==IWL_CMD_PENDING);
   assert(m.tx_count==before_records+1);
   const struct iwl8265_model_tx*t=&m.tx[before_records];
   assert(t->queue==0&&t->slot==slot&&t->kick==slot+1);
   assert(t->ring_bus==TX_BUS&&t->tfd_bus==TX_BUS+slot*IWL_CMD_TFD_BYTES);
   assert(t->data_bus==TX_BUS+IWL_CMD_RING_BYTES+slot*IWL_CMD_RT_STRIDE);
   const enum iwl_nvm_result r=iwl8265_cmd_hw_poll(&qs.hw);
   assert(r==IWL_NVM_ACCEPTED);
   assert(qs.cmd.state==IWL_CMD_IDLE);
   continue;
  }
  if(iwl8265_join_tx_ready(&join)){
   if(qs.cmd.state==IWL_CMD_CAL_WAIT)qs.cmd.state=IWL_CMD_IDLE;
   assert(qs.cmd.state==IWL_CMD_IDLE);
   const unsigned before=join.tx_count;
   const unsigned before_records=m.tx_count;
   assert(iwl8265_cmd_hw_join_tx(&qs.hw));
   assert(join.tx_count==before+1);
   assert(m.tx_count==before_records+1);
   assert(qs.cmd.state==IWL_CMD_CAL_WAIT);
   continue;
  }
  if(iwl8265_join_waiting(&join)){
   if(qs.cmd.state!=IWL_CMD_CAL_WAIT)qs.cmd.state=IWL_CMD_CAL_WAIT;
   const enum iwl_join_step before=join.step;
   inject_join_reply(&join,&dhcp_replies);
   const enum iwl_nvm_result r=iwl8265_cmd_hw_poll(&qs.hw);
   assert(join.step!=before);
   if(join.step==IWL_JOIN_DONE){
    assert(r==IWL_NVM_COMPLETE&&qs.cmd.state==IWL_CMD_DONE);
   }else{
    assert(r==IWL_NVM_IGNORE&&qs.cmd.state==IWL_CMD_CAL_WAIT);
   }
   continue;
  }
  assert(0);
 }
 assert(dhcp_replies==2);
 assert(join.step==IWL_JOIN_DONE);
 assert(qs.hw.phase==IWL_CMD_HW_ACTIVE);
 assert(m.tx_count==16&&m.command_count==8&&m.command_replies==8);
 assert(m.join_tx_count==8);
 assert(m.rx_closed==17&&fixture_rx.next==17);
 assert(fixture_rx.posted==32&&m.rx_posted==32);
 assert(m.rx_pages_written==17);
 assert(get16(rxmem+IWL_RX_STATUS)==17);
 assert(m.command_count==8&&qs.cmd.producer==8);
 struct iwl8265_model_tx cmd_rec[8];
 const struct iwl8265_model_tx *join_rec[8];
 unsigned ci=0,ji=0;
 for(unsigned i=0;i<m.tx_count;i++){
  if(m.tx[i].queue==0){assert(ci<8);cmd_rec[ci++]=m.tx[i];}
  else{assert(ji<8);join_rec[ji++]=&m.tx[i];}
 }
 assert(ci==8&&ji==8&&m.tx_count==16);
 static const unsigned ops[8]={0x28,0x08,0x18,0x1d,0x28,0x17,0x17,0x1d};
 static const unsigned lens[8]={152,40,52,16,152,80,80,16};
 for(unsigned i=0;i<8;i++){
  const struct iwl8265_model_tx*t=&cmd_rec[i];
  assert(t->length==lens[i]);
  assert(t->data[0]==ops[i]&&t->data[1]==0);
  assert(t->data[2]==i&&t->data[3]==0);
  if(ops[i]==0x1d){
   if(i==3)assert(t->data[6]==8&&t->data[7]==5);
   else assert(t->data[6]==0&&t->data[7]==4);
  }
 }
 static const unsigned q_seq[8]={5,5,4,4,4,4,4,4};
 static const unsigned slot_seq[8]={0,1,0,1,2,3,4,5};
 static const uint32_t kick_seq[8]={0x500,0x501,0x400,0x401,0x402,0x403,0x404,0x405};
 static const unsigned frame_len[8]={30,71,32+sizeof FIX_MSG2,32+sizeof FIX_MSG4+16,0,0,0,0};
 for(unsigned i=0;i<8;i++){
  const struct iwl8265_model_tx*t=join_rec[i];
  const unsigned q=q_seq[i];
  assert(t->queue==q&&t->slot==slot_seq[i]&&t->kick==kick_seq[i]);
  assert(t->ring_bus==(q==5?STAGE_BUS+IWL_JOIN_RING_BYTES:STAGE_BUS));
  assert(t->tfd_bus==t->ring_bus+(uint64_t)slot_seq[i]*IWL_JOIN_TFD_BYTES);
  assert(t->data_bus==STAGE_BUS+IWL_JOIN_RING_TOTAL+(uint64_t)i*IWL_JOIN_FRAME_BYTES);
  assert(t->length==56+get16(t->data));
  assert(t->data[49]==60);
  assert(t->data[50]==(q==5?3:15));
  assert(t->data[51]==(q==5?8:0));
  if(i==0){
   assert(t->length==86&&get16(t->data)==30);
   assert(get32(t->data+4)==((1u<<3)|(1u<<13)));
   assert(get16(t->data+56)==0x00b0);
   assert(!memcmp(t->data+56+4,FIX_BSSID,6));
   assert(!memcmp(t->data+56+10,FIX_STA,6));
  }else if(i==1){
   assert(t->length==127&&get16(t->data)==71);
   assert(get32(t->data+4)==((1u<<3)|(1u<<13)));
   assert(get16(t->data+56)==0x0000);
  }else if(i==2){
   assert(t->data[17]==0);
   assert(get32(t->data+4)==(1u<<3));
   assert(get16(t->data)==frame_len[2]);
   assert(!memcmp(t->data+56+32,FIX_MSG2,sizeof FIX_MSG2));
   assert((t->data[56+1]&0x40)==0);
  }else if(i==3){
   assert(t->data[17]==0x12);
   assert(get32(t->data+4)==((1u<<3)|(1u<<6)));
   assert(get16(t->data)==frame_len[3]);
   assert(!memcmp(t->data+56+32,FIX_MSG4,sizeof FIX_MSG4));
   assert((t->data[56+1]&0x40)!=0);
  }else{
   assert(t->data[17]==0x12);
   assert(get32(t->data+4)==((1u<<3)|(1u<<6)));
   assert((t->data[56+1]&0x40)!=0);
  }
 }
 uint32_t v=0;
 assert(iwl8265_model_prph_get(&m,0xa02c2c,&v)&&v==2); /* WR5 */
 assert(iwl8265_model_prph_get(&m,0xa02c7c,&v)&&v==2); /* RD5 */
 assert(iwl8265_model_prph_get(&m,0xa02c28,&v)&&v==6); /* WR4 */
 assert(iwl8265_model_prph_get(&m,0xa02c78,&v)&&v==6); /* RD4 */
 assert(iwl8265_cmd_hw_close(&qs.hw));
 assert(qs.hw.phase==IWL_CMD_HW_QUIET);
 assert(m.regs[0x1de0/4]==0&&m.regs[0x1d20/4]==0&&m.regs[0x1d60/4]==0);
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&link.stopped&&m.pci_command==0x0002);
 assert(m.regs[0x197c/4]==0x01f00000u);
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0&&!m.contained);
 iwl8265_join_wipe(&join);
 uint8_t any=0;
 for(size_t i=0;i<sizeof join;i++)any|=((const uint8_t*)&join)[i];
 assert(!any);
 wifi_credentials_destroy(&cred);
}

/* Optional pinned real firmware path. The default host test does not need
 * the external image; when passed, it exercises the same model through
 * iwl8265_boot_run with the pinned SHA-256 gate and all 11 chunks. */
static unsigned fw_chunks;
static int fw_preflight(void*ctx){assert(ctx==&m);return 1;}
static int fw_start(void*ctx,const struct iwl8265_rx_layout*layout){
 assert(ctx==&m);
 assert(layout->posted==IWL_RX_POST);
 assert(layout->descriptor_reg==(RX_BUS>>8));
 assert(layout->status_reg==(RX_BUS+IWL_RX_STATUS)>>4);
 if(!iwl8265_link_prepare(&link,&lio,PHY_SKU))return 0;
 m.link=&link;
 if(!iwl8265_fh_prime_receive(&fh,layout))return 0;
 link.stage=IWL_LINK_RX_POINTERS;
 if(!iwl8265_link_arm(&link,WARM_BUS))return 0;
 if(!iwl8265_fh_activate_receive(&fh,layout,rx_clock))return 0;
 if(!iwl8265_fh_release_cpu(&fh))return 0;
 m.require_uploads=1;m.required_uploads=11;m.auto_alive=1;m.service_latency_us=20;
 return 1;
}
static const uint8_t *fw_image;
static int fw_transfer(void*ctx,const struct iwl8265_chunk*c,
                       const struct iwl8265_fh_write*w,uint32_t*ack){
 assert(ctx==&m&&fw_image);
 assert(c->length&&c->length<=sizeof stage);
 assert(c->ticket==fw_chunks+1);
 assert(!memcmp(stage,fw_image+c->source,c->length));
 if(!iwl8265_fh_transfer(&fh,c,w,ack))return 0;
 assert(*ack==c->ticket);
 assert(m.last_upload_dest==c->destination&&m.last_upload_length==c->length&&
        m.last_upload_dma==STAGE_BUS);
 const void *stored=iwl8265_model_sram_ptr(&m,c->destination,c->length);
 assert(stored&&!memcmp(stored,fw_image+c->source,c->length));
 fw_chunks++;
 return 1;
}
static int fw_section(void*ctx,unsigned cpu,unsigned n){
 assert(ctx==&m);return iwl8265_fh_section(&fh,cpu,n);
}
static int fw_cpu_done(void*ctx,unsigned cpu){
 assert(ctx==&m);return iwl8265_fh_cpu_done(&fh,cpu);
}
static int fw_sync_rx(void*ctx,unsigned us){
 assert(ctx==&m&&us==IWL_FW_ALIVE_STEP);
 iwl8265_model_tick(&m,us);
 return 1;
}
static int fw_stop(void*ctx){
 assert(ctx==&m);
 return iwl8265_fh_stop(&fh);
}
static int fw_prepare(void*ctx,struct iwl_boot_buffers*out){
 assert(ctx==&m);
 *out=(struct iwl_boot_buffers){
  .rx={rxmem,RX_BUS,IWL_RX_BYTES},
  .stage={stage,STAGE_BUS,IWL8265_CHUNK_MAX}};
 return 1;
}
static int fw_expose(void*ctx){assert(ctx==&m);return 1;}
static int fw_release(void*ctx,int quiet){assert(ctx==&m&&quiet);return 1;}

static void run_optional_firmware(const char*path){
 FILE*f=fopen(path,"rb");
 assert(f);
 fseek(f,0,SEEK_END);
 const long n=ftell(f);
 assert(n==2432528);
 rewind(f);
 uint8_t*fw=malloc((size_t)n);
 assert(fw&&fread(fw,1,(size_t)n,f)==(size_t)n&&fgetc(f)==EOF);
 fclose(f);
 struct iwl8265_upload upload;
 struct iwl8265_fw_profile profile;
 assert(iwl8265_upload_begin(&upload,fw,(size_t)n,IWL8265_INIT,IWL8265_CHUNK_MAX));
 assert(iwl8265_read_profile(fw,(size_t)n,&profile));
 assert(profile.dqa&&profile.command_queue==0&&profile.nvm_version==3);
 model_reset_only();
 fw_chunks=0;
 fw_image=fw;
 const struct iwl8265_boot_ops ops={.ctx=&m,.preflight=fw_preflight,
  .start_rx=fw_start,.transfer=fw_transfer,.section=fw_section,
  .cpu_done=fw_cpu_done,.sync_rx=fw_sync_rx,.stop=fw_stop,
  .wait={wait_begin,wait_poll}};
 const struct iwl_boot_memory mem={.ctx=&m,.prepare=fw_prepare,
  .expose=fw_expose,.release=fw_release};
 const enum iwl8265_boot_result r=iwl8265_boot_run(&mem,&ops,fw,(size_t)n);
 if(r!=IWL_BOOT_ALIVE){
  fprintf(stderr,"boot r=%d chunks=%u uploads=%u faults=%x guard=%u pending=%u "
   "dest=%x dma=%llx len=%x release=%x rxcfg=%x rxposted=%u rxclosed=%u "
   "alive=%u time=%llu logs=%u fhphase=%d\n",
   (int)r,fw_chunks,m.upload_count,m.faults,m.guard_failures,m.uploads_pending,
   m.upload_dest,(unsigned long long)m.upload_dma,m.upload_length,m.release_cpu,
   m.rx_config,m.rx_posted,m.rx_closed,m.alive_sent,
   (unsigned long long)m.time_us,m.log_count,(int)fh.phase);
  const unsigned start=m.log_count>12?m.log_count-12:0;
  for(unsigned i=start;i<m.log_count;i++)
   fprintf(stderr," log %03x=%08x\n",m.log[i].reg,m.log[i].value);
 }
 assert(r==IWL_BOOT_ALIVE);
 assert(fw_chunks==11&&m.upload_count==11&&m.tx_count==0&&m.command_count==0);
 assert(m.last_upload_dest==0x80458000u&&m.last_upload_length==0xe8acu);
 assert(m.alive_sent&&m.rx_closed==1&&m.rx_pages_written==1);
 assert(get16(rxmem+IWL_RX_STATUS)==1);
 assert(iwl8265_model_rx_ring_valid(&m,8));
 assert(m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 assert(m.regs[0x1c00/4]==0&&m.faults==0&&m.guard_failures==0);
 assert(m.pci_contained==0&&!m.contained);
 free(fw);
 puts("PASS: pinned 8265 firmware boots 11 chunks through the 8265 model to ALIVE and verifies shutdown");
}

int main(int argc,char**argv){
 test_pci_and_register_guards();
 test_sw_reset_and_rf();
 test_rx_pointer_failure();
 test_init_and_interrupts();
 test_timeout_and_bad_descriptors();
 test_dma_guard();
 test_reset_rf_and_radio_blocked_alive();
 test_join_and_tx_rx();
 if(argc==2)run_optional_firmware(argv[1]);
 puts("PASS: 8265 register map, exact RX_POINTERS stop/prime, DMA guards, synthetic firmware ALIVE/NVM, join/TX/RX, timeout, bad descriptor, reset and RF kill");
 return 0;
}
