/* Model-driven regression tests for the failure paths named in the
 * ThinkPad 8265 handoff. Test-only: no production source includes this. */
#include "iwl8265_model.h"
#include "iwl8265_link.h"
#include "iwl8265_fh_transport.h"
#include "iwl8265_command.h"
#include "iwl8265_init_rx.h"
#include "iwl8265_join_transport.h"
#include "iwl8265_runtime_session.h"
#include "iwl8265_survey_transport.h"
#include "iwl8265_scan.h"
#include "iwl8265_init_session.h"
#include "iwl8265_fw_profile.h"
#include "dmar_guard.h"
#include "native_init_trial.h"
#include "graphics.h"
#include "wifi_credentials.h"
#include "wifi_dhcp.h"
#include "wifi_dns.h"
#include "wifi_join_fixture.h"
#include "wifi_net.h"
#include "wifi_update.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define RX_BUS UINT64_C(0xe30000000)
#define TX_BUS UINT64_C(0xe20000000)
#define BC_BUS UINT64_C(0xe40000000)
#define STAGE_BUS UINT64_C(0xe50000000)
#define WARM_BUS UINT64_C(0x18000000)
#define PHY_SKU 0x00330018u
#define EPOCH UINT64_C(0x5a5a)
#define ADAPTER UINT64_C(0xa1b2c3d4)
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
static struct iwl8265_init_rx fixture_rx;
static struct iwl8265_rx_layout fixture_layout;
static uint64_t wait_deadline;
static unsigned saw_irq_asserted;
static unsigned dmar_enabled, dmar_gsts;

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

static const uint8_t upload_pattern[64]={
 0x5a,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff,
 0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,0x10,
 0xc3,0x3c,0xa5,0x5a,0x0f,0xf0,0x69,0x96,0xde,0xad,0xbe,0xef,0xca,0xfe,0xba,0xbe,
 0x10,0x20,0x30,0x40,0x50,0x60,0x70,0x80,0x90,0xa0,0xb0,0xc0,0xd0,0xe0,0xf0,0x07
};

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

/* Firmware MPDU wrapper and encrypted 802.11 data wrappers. */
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

/* Report/label/detail assertions through production functions. */
static void check_report(const struct native_init_report*r,const char*want_qr,
 const char*want_label,const char*want_detail,const char*want_update,const char*want_note){
 char qr[INIT_REPORT_LEN];
 native_init_text(r,qr);
 if(strcmp(qr,want_qr)){
  fprintf(stderr,"report: got %s\n        want %s\n",qr,want_qr);
 }
 assert(!strcmp(qr,want_qr));
 const char*label=native_init_screen_label(r);
 if(strcmp(label,want_label))fprintf(stderr,"label: got %s want %s\n",label,want_label);
 assert(!strcmp(label,want_label));
 const char*detail=native_init_screen_detail(r);
 if(strcmp(detail,want_detail))fprintf(stderr,"detail: got %s want %s\n",detail,want_detail);
 assert(!strcmp(detail,want_detail));
 const char*update=native_init_update_detail(r);
 if(strcmp(update,want_update))fprintf(stderr,"update: got %s want %s\n",update,want_update);
 assert(!strcmp(update,want_update));
 const char*note=native_init_update_note(r);
 if(strcmp(note,want_note))fprintf(stderr,"note: got %s want %s\n",note,want_note);
 assert(!strcmp(note,want_note));
}
static struct native_init_report startup_report(enum iwl8265_boot_result result,
 enum iwl8265_link_stage stage){
 struct native_init_report r;
 memset(&r,0,sizeof r);
 r.pci=IWL_NATIVE_WINDOW_READY;r.dma=DMAR_IDENTITY;r.timer=WIFI_TIME_PM;
 r.result=result;r.stage=native_init_stage_for_result(result,stage);
 r.ran=1;
 return r;
}

/* Path 1: scan finds nothing. */
static void push_survey_frame(const void*frame,size_t len){
 assert(iwl8265_model_push_mpdu(&m,frame,len));
}
static void test_scan_finds_nothing(void){
 struct queue_set qs;
 open_queue(&qs,1);
 assert(qs.cmd.runtime==1&&qs.cmd.epoch==0);
 struct iwl8265_fw_profile profile={.phy_sku=PHY_SKU,.dqa=1,.nvm_version=3,
  .command_queue=0,.paging_abi=1,.lar=1,.lar_v3=1,.mcc_current=1,.umac_scan=1,
  .scan_channels=IWL_SCAN_FW_SLOTS,.scan_abi=7,.scan_config_abi=2,
  .adaptive_dwell=1,.adaptive_dwell_v2=0,.scan_ext_tail=0};
 const uint64_t rx20=UINT64_C(1)|(UINT64_C(1)<<5)|(UINT64_C(1)<<10);
 struct iwl8265_scan_board board={.rx20=rx20,.nvm_version=0xe39u,.bands=3,
  .lar=1,.tx_ant=3,.rx_ant=3};
 struct iwl8265_calibration cal={0};
 cal.phase=IWL_CAL_READY;cal.epoch=EPOCH;cal.adapter=ADAPTER;
 cal.board_channels=rx20;cal.tx_ant=3;cal.phy=(3u<<20);
 struct iwl8265_pager pager={0};
 pager.phase=IWL_PG_READY;pager.adapter=ADAPTER;pager.epoch=EPOCH;
 struct iwl8265_survey_transport survey={0};
 assert(iwl8265_survey_begin(&survey,&profile,&board,&cal,EPOCH,IWL_SURVEY_BOOT_POLICY));
 qs.cmd.adapter=ADAPTER;qs.cmd.epoch=EPOCH;qs.cmd.cal=&cal;qs.cmd.pager=&pager;
 qs.cmd.state=IWL_CMD_DONE;
 assert(iwl8265_command_survey(&qs.cmd,&survey));
 assert(qs.cmd.state==IWL_CMD_IDLE&&qs.cmd.survey==&survey);
 unsigned guard=0;
 while(survey.step!=IWL_SURVEY_LISTEN&&survey.step!=IWL_SURVEY_READY&&
       survey.step!=IWL_SURVEY_FAILED&&++guard<20){
  assert(qs.cmd.state==IWL_CMD_IDLE&&!survey.pending);
  assert(iwl8265_cmd_hw_issue(&qs.hw));
  assert(qs.cmd.state==IWL_CMD_PENDING);
  assert(iwl8265_cmd_hw_poll(&qs.hw)==IWL_NVM_ACCEPTED);
 }
 assert(guard==6);
 assert(survey.step==IWL_SURVEY_LISTEN&&!survey.pending);
 assert(m.command_count==6&&m.command_replies==6&&m.tx_count==6);
 assert(m.join_tx_count==0);
 /* Unrelated WPA2 network plus a matching completion: no requested SSID. */
 static const uint8_t rsn[20]={1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0};
 uint8_t phy[72]={0};
 phy[0]=0xc0;phy[3]=0x80;put16(phy+4+20,1);put16(phy+4+22,1);
 uint8_t beacon[128]={0};
 const char other_name[]="Guest-2.4";
 beacon[0]=0x80;beacon[16]=2;beacon[21]=1;
 put16(beacon+34,0x0411);
 size_t at=36;
 beacon[at++]=0;beacon[at++]=(uint8_t)(sizeof other_name-1);
 memcpy(beacon+at,other_name,sizeof other_name-1);at+=sizeof other_name-1;
 beacon[at++]=3;beacon[at++]=1;beacon[at++]=1;
 beacon[at++]=48;beacon[at++]=(uint8_t)sizeof rsn;
 memcpy(beacon+at,rsn,sizeof rsn);at+=sizeof rsn;
 uint8_t mpdu[256]={0};
 mpdu[0]=0xc1;mpdu[3]=0x80;put16(mpdu+4,(unsigned)at);memcpy(mpdu+8,beacon,at);
 put32(mpdu+8+at,3);
 uint8_t complete[20]={0};
 complete[0]=0x0f;complete[1]=1;complete[3]=0x80;put32(complete+4,0x100);
 complete[10]=1;
 assert(qs.cmd.state==IWL_CMD_CAL_WAIT);
 push_survey_frame(phy,sizeof phy);
 push_survey_frame(mpdu,12+at);
 push_survey_frame(complete,sizeof complete);
 assert(iwl8265_cmd_hw_poll(&qs.hw)==IWL_NVM_COMPLETE);
 assert(qs.cmd.state==IWL_CMD_DONE);
 assert(survey.step==IWL_SURVEY_READY&&!survey.pending);
 struct iwl_survey_view view;
 assert(iwl8265_survey_present(&survey,&view));
 assert(view.count==1&&!strcmp(view.name[0],other_name));
 struct iwl8265_scan_target target;
 enum iwl8265_scan_match match=IWL_SCAN_MATCH_WPA2;
 assert(iwl8265_scan_select(&survey.survey,FIX_SSID,sizeof FIX_SSID,&target,&match));
 assert(match==IWL_SCAN_MATCH_NONE);
 const enum iwl_runtime_result rr=IWL_RT_JOIN_NO_NETWORK;
 const enum iwl8265_boot_result boot=native_init_runtime_result(rr);
 assert(boot==IWL_BOOT_JOIN_NO_NETWORK);
 struct native_init_report r;
 memset(&r,0,sizeof r);
 r.pci=IWL_NATIVE_WINDOW_READY;r.dma=DMAR_IDENTITY;r.timer=WIFI_TIME_PM;
 r.result=boot;r.stage=native_init_stage_for_result(boot,IWL_LINK_JOIN_ACTIVE);
 r.ran=1;r.chunks=11;r.transfer=IWL_FH_SECTION;
 r.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN;
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=27 A=28 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000",
  "REQUESTED NETWORK NOT FOUND","SURVEY NETWORK MATCH","NO UPDATE ACTION",
  "NO USB STAGE / ACTIVE UNCHANGED");
 assert(m.rx_closed==10&&fixture_rx.next==10);
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0);
 assert(iwl8265_cmd_hw_close(&qs.hw));
 assert(iwl8265_fh_stop(&fh));
 assert(m.pci_command==0x0002&&m.join_tx_count==0);
}

/* Path 2-4: join, DHCP and DNS failure transport driven by the model. */
struct tx_counts {
 unsigned auth,assoc,eapol2,eapol4,dhcp,dns,icmp,update_dns,update_tcp;
};
struct wait_plan {
 int auth_reject,auth_timeout;
 int dhcp_timeout,dhcp_nak;
 int dns_timeout,dns_nxdomain;
 int update_dns_timeout,update_dns_nxdomain;
 int update_tcp_timeout,update_tcp_rst,update_http_404;
 unsigned dhcp_replies,update_tcp_tx_frames,http_synack_sent;
};
struct join_harness {
 struct queue_set qs;
 struct iwl8265_join_transport join;
 struct wifi_credentials cred;
 uint8_t payload[256];
 struct tx_counts tx;
};
static int stage_should_not_run(void*ctx,const unsigned char*manifest,size_t manifest_len,
 const unsigned char*sig,size_t sig_len,const unsigned char*payload,size_t payload_len,
 struct signed_update_report*report){
 (void)ctx;(void)manifest;(void)manifest_len;(void)sig;(void)sig_len;
 (void)payload;(void)payload_len;(void)report;
 return SU_IO_ERROR;
}
static void begin_join(struct join_harness*h,const uint8_t*pass,size_t pass_len,int update){
 memset(h,0,sizeof *h);
 open_queue(&h->qs,1);
 wifi_credentials_init(&h->cred);
 h->cred.ssid_len=(uint8_t)sizeof FIX_SSID;
 memcpy(h->cred.ssid,FIX_SSID,sizeof FIX_SSID);
 h->cred.pass_len=(uint8_t)pass_len;
 memcpy(h->cred.pass,pass,pass_len);
 h->cred.field=WIFI_CRED_FIELD_READY;
 assert(iwl8265_join_begin(&h->join,&h->cred,FIX_BSSID,6,FIX_STA,FIX_SNONCE,3,3,EPOCH));
 uint8_t *dummy=(uint8_t*)bcmem; /* Nonzero marker; join bind never dereferences these. */
 h->qs.cmd.pager=(struct iwl8265_pager*)(void*)dummy;
 h->qs.cmd.cal=(struct iwl8265_calibration*)(void*)dummy;
 h->qs.cmd.join=&h->join;
 assert(iwl8265_cmd_hw_join_bind(&h->qs.hw,&h->join,stage,sizeof stage,STAGE_BUS));
 if(update){
  struct wifi_update_request req={0};
  req.url="http://updates.example.test:8080/voramnia/";
  req.payload=h->payload;req.payload_cap=sizeof h->payload;
  req.stage=stage_should_not_run;
  assert(iwl8265_join_set_update(&h->join,&req));
 }
}
static void advance_join_command(struct join_harness*h){
 if(h->qs.cmd.state==IWL_CMD_CAL_WAIT)h->qs.cmd.state=IWL_CMD_IDLE;
 assert(h->qs.cmd.state==IWL_CMD_IDLE);
 const unsigned before=m.tx_count;
 assert(iwl8265_cmd_hw_issue(&h->qs.hw));
 assert(h->qs.cmd.state==IWL_CMD_PENDING&&m.tx_count==before+1);
 const enum iwl_nvm_result r=iwl8265_cmd_hw_poll(&h->qs.hw);
 assert(r==IWL_NVM_ACCEPTED||r==IWL_NVM_COMPLETE);
 if(r==IWL_NVM_COMPLETE){
  assert(h->qs.cmd.state==IWL_CMD_DONE&&h->join.step==IWL_JOIN_FAILED);
 }else{
  assert(h->qs.cmd.state==IWL_CMD_IDLE&&h->join.step!=IWL_JOIN_FAILED);
 }
}
static void advance_join_tx(struct join_harness*h){
 if(h->qs.cmd.state==IWL_CMD_CAL_WAIT)h->qs.cmd.state=IWL_CMD_IDLE;
 assert(h->qs.cmd.state==IWL_CMD_IDLE);
 const enum iwl_join_step step=h->join.step;
 const unsigned before_records=m.tx_count,before_tx=h->join.tx_count;
 assert(iwl8265_cmd_hw_join_tx(&h->qs.hw));
 assert(h->join.tx_count==before_tx+1&&m.tx_count==before_records+1);
 assert(h->qs.cmd.state==IWL_CMD_CAL_WAIT);
 switch(step){
 case IWL_JOIN_AUTH_TX:h->tx.auth++;break;
 case IWL_JOIN_ASSOC_TX:h->tx.assoc++;break;
 case IWL_JOIN_EAPOL2_TX:h->tx.eapol2++;break;
 case IWL_JOIN_EAPOL4_TX:h->tx.eapol4++;break;
 case IWL_JOIN_DHCP_TX:h->tx.dhcp++;break;
 case IWL_JOIN_DNS_TX:h->tx.dns++;break;
 case IWL_JOIN_ICMP_TX:h->tx.icmp++;break;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_TX:h->tx.update_dns++;break;
 case IWL_JOIN_UPDATE_TCP_TX:h->tx.update_tcp++;break;
#endif
 default:assert(0);
 }
}
static void poll_join_page(struct join_harness*h){
 assert(h->qs.cmd.state==IWL_CMD_CAL_WAIT);
 const enum iwl_join_step before=h->join.step;
 const enum iwl_nvm_result r=iwl8265_cmd_hw_poll(&h->qs.hw);
 assert(h->join.step!=before);
 if(h->join.step==IWL_JOIN_DONE||h->join.step==IWL_JOIN_FAILED){
  assert(r==IWL_NVM_COMPLETE&&h->qs.cmd.state==IWL_CMD_DONE);
 }else{
  assert(r==IWL_NVM_IGNORE&&h->qs.cmd.state==IWL_CMD_CAL_WAIT);
 }
}
static void inject_dhcp(struct join_harness*h,struct wait_plan*plan,unsigned type){
 uint8_t payload[300],ip[800];
 const size_t plen=dhcp_msg(payload,type,h->join.dhcp.xid,
  wifi_ip4(192,168,50,23),wifi_ip4(192,168,50,1),wifi_ip4(255,255,255,0),
  wifi_ip4(192,168,50,1),wifi_ip4(192,168,50,53),3600,h->join.sta);
 const int ilen=wifi_net_udp4_build(ip,sizeof ip,(uint16_t)(0x1234+plan->dhcp_replies),
  wifi_ip4(192,168,50,1),0xffffffffu,67,68,payload,plen);
 assert(ilen>0);
 push_data(h->join.bssid,h->join.sta,0x0800,ip,(size_t)ilen,1);
}
static void inject_dns(struct join_harness*h,const char*host,uint16_t txid,
                       uint16_t dport,int bad_rcode){
 uint8_t dns[256],ip[512];
 const size_t dlen=dns_answer(dns,sizeof dns,txid,host,wifi_ip4(192,168,50,80));
 if(bad_rcode)dns[3]|=3; /* NXDOMAIN: no distinct DNS error code exists. */
 const int ilen=wifi_net_udp4_build(ip,sizeof ip,0x2345,h->join.dhcp.lease.dns[0],
  h->join.dhcp.lease.address,53,dport,dns,dlen);
 assert(ilen>0);
 push_data(h->join.bssid,h->join.sta,0x0800,ip,(size_t)ilen,1);
}
static void inject_icmp_reply(struct join_harness*h){
 uint8_t ip[128];
 memset(ip,0,sizeof ip);
 const size_t ilen=16,total=20+ilen;
 ip[0]=0x45;ip[2]=(uint8_t)(total>>8);ip[3]=(uint8_t)total;
 put16be(ip+4,0x4040);put16be(ip+6,0x4000);ip[8]=64;ip[9]=1;
 ip[12]=(uint8_t)(h->join.dhcp.lease.gateway>>24);
 ip[13]=(uint8_t)(h->join.dhcp.lease.gateway>>16);
 ip[14]=(uint8_t)(h->join.dhcp.lease.gateway>>8);
 ip[15]=(uint8_t)h->join.dhcp.lease.gateway;
 ip[16]=(uint8_t)(h->join.dhcp.lease.address>>24);
 ip[17]=(uint8_t)(h->join.dhcp.lease.address>>16);
 ip[18]=(uint8_t)(h->join.dhcp.lease.address>>8);
 ip[19]=(uint8_t)h->join.dhcp.lease.address;
 put16be(ip+10,wifi_net_checksum(ip,20));
 uint8_t*ic=ip+20;
 ic[0]=0;ic[1]=0;put16be(ic+4,0x564f);put16be(ic+6,1);
 memcpy(ic+8,"VORAMNIA",8);
 put16be(ic+2,wifi_net_checksum(ic,ilen));
 push_data(h->join.bssid,h->join.sta,0x0800,ip,total,1);
}
static void inject_update_tcp(struct join_harness*h,uint32_t seq,uint32_t ack,
 uint8_t flags,const void*payload,size_t plen){
 uint8_t ip[1500];
 const struct wifi_update*u=&h->join.update;
 const int ilen=wifi_net_tcp4_build(ip,sizeof ip,0x3456,u->dst,u->src,
  u->dport,u->sport,seq,ack,flags,65535,payload,plen);
 assert(ilen>0);
 push_data(h->join.bssid,h->join.sta,0x0800,ip,(size_t)ilen,1);
}
static void plan_wait(struct join_harness*h,struct wait_plan*plan){
 struct iwl8265_join_transport*j=&h->join;
 switch(j->step){
 case IWL_JOIN_AUTH_WAIT:
  if(plan->auth_timeout){(void)iwl8265_join_timeout(j);return;}
  if(plan->auth_reject){
   uint8_t f[sizeof FIX_AUTH_RESP];
   memcpy(f,FIX_AUTH_RESP,sizeof FIX_AUTH_RESP);
   f[28]=1; /* non-zero authentication status closes the request */
   push_mpdu(f,sizeof f,3);
  }else push_mpdu(FIX_AUTH_RESP,sizeof FIX_AUTH_RESP,3);
  poll_join_page(h);return;
 case IWL_JOIN_ASSOC_WAIT:
  push_mpdu(FIX_ASSOC_RESP,sizeof FIX_ASSOC_RESP,3);
  poll_join_page(h);return;
 case IWL_JOIN_EAPOL1_WAIT:
  push_data(j->bssid,j->sta,0x888e,FIX_MSG1,sizeof FIX_MSG1,0);
  poll_join_page(h);return;
 case IWL_JOIN_EAPOL3_WAIT:
  push_data(j->bssid,j->sta,0x888e,FIX_MSG3,sizeof FIX_MSG3,0);
  poll_join_page(h);return;
 case IWL_JOIN_DHCP_WAIT: {
  if(plan->dhcp_timeout){(void)iwl8265_join_timeout(j);return;}
  const unsigned type=plan->dhcp_nak?6:(plan->dhcp_replies?5:2);
  plan->dhcp_replies++;
  inject_dhcp(h,plan,type);
  poll_join_page(h);return;
 }
 case IWL_JOIN_DNS_WAIT:
  if(plan->dns_timeout){(void)iwl8265_join_timeout(j);return;}
  inject_dns(h,"example.com",j->dns.txid,53000,plan->dns_nxdomain);
  poll_join_page(h);return;
 case IWL_JOIN_ICMP_WAIT:
  inject_icmp_reply(h);
  poll_join_page(h);return;
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 case IWL_JOIN_UPDATE_DNS_WAIT:
  if(plan->update_dns_timeout){(void)iwl8265_join_timeout(j);return;}
  inject_dns(h,"updates.example.test",j->update_dns.txid,53001,plan->update_dns_nxdomain);
  poll_join_page(h);return;
 case IWL_JOIN_UPDATE_TCP_WAIT:
  if(plan->update_tcp_timeout){(void)iwl8265_join_timeout(j);return;}
  if(plan->update_tcp_rst){
   inject_update_tcp(h,0,0,WIFI_TCP_RST,0,0);
   plan->update_tcp_tx_frames++;
   poll_join_page(h);return;
  }
  if(plan->update_http_404){
   if(!plan->http_synack_sent){
    plan->http_synack_sent=1;
    inject_update_tcp(h,0x12345678u,j->update.iss+1,WIFI_TCP_SYN|WIFI_TCP_ACK,0,0);
   }else{
    static const char response[]="HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
    inject_update_tcp(h,j->update.rcv_nxt,j->update.snd_nxt,
     WIFI_TCP_PSH|WIFI_TCP_ACK,response,sizeof response-1);
   }
   poll_join_page(h);return;
  }
  assert(0);
#endif
 default:assert(0);
 }
}
static enum iwl_runtime_result drive_join(struct join_harness*h,struct wait_plan*plan){
 unsigned guard=0;
 for(;;){
  assert(++guard<1000);
  if(h->join.step==IWL_JOIN_DONE)return IWL_RT_JOIN_ACTIVE_DONE;
  if(h->join.step==IWL_JOIN_FAILED)return iwl8265_join_failure_result(&h->join);
  if(iwl8265_join_command_ready(&h->join)){advance_join_command(h);continue;}
  if(iwl8265_join_tx_ready(&h->join)){advance_join_tx(h);continue;}
  if(iwl8265_join_waiting(&h->join)){
   if(h->qs.cmd.state!=IWL_CMD_CAL_WAIT)h->qs.cmd.state=IWL_CMD_CAL_WAIT;
   plan_wait(h,plan);continue;
  }
  assert(0);
 }
}
static void join_report(struct native_init_report*r,enum iwl_runtime_result rr,
 const struct iwl8265_join_transport*j,unsigned chunks,
 enum iwl8265_fh_phase transfer,unsigned observations){
 memset(r,0,sizeof *r);
 r->pci=IWL_NATIVE_WINDOW_READY;r->dma=DMAR_IDENTITY;r->timer=WIFI_TIME_PM;
 r->result=native_init_runtime_result(rr);r->ran=1;
 r->chunks=chunks;r->transfer=transfer;r->observations=observations;
 if(j){
  r->join_stage=(uint8_t)iwl8265_join_reported_stage(j);
  r->join_error=j->error;
  r->update_status=j->update_status;r->update_stage=j->update_stage;
  r->join_matched=1;r->join_channel=j->channel;
  memcpy(r->join_bssid,j->bssid,6);
 }
 r->stage=native_init_stage_for_result(r->result,IWL_LINK_JOIN_ACTIVE);
}
static void close_join(struct join_harness*h){
 assert(iwl8265_cmd_hw_close(&h->qs.hw));
 assert(h->qs.hw.phase==IWL_CMD_HW_QUIET);
 assert(iwl8265_fh_stop(&fh));
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0&&!m.contained);
 assert(m.pci_command==0x0002);
 iwl8265_join_wipe(&h->join);
 wifi_credentials_destroy(&h->cred);
}
static void test_join_failure_paths(void){
 /* Firmware rejects authentication: no retry, no containment, exact text. */
 {
  struct join_harness h;struct wait_plan plan={.auth_reject=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_REJECTED);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_REJECTED);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_AUTH_WAIT);
  assert(h.tx.auth==1&&m.join_tx_count==1&&m.command_count==4&&m.tx_count==5);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=34 R=01 C=11 X=17 F=03 E=00 H=00 J=0601000000",
   "WPA2 JOIN REJECTED","JOIN AUTH WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
 /* Wrong passphrase: EAPOL msg3 fails MIC; failed stage survives retire. */
 {
  struct join_harness h;struct wait_plan plan={0};
  begin_join(&h,FIX_WRONG_PASS,sizeof FIX_WRONG_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_REJECTED);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_BAD_MIC);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_EAPOL3_WAIT);
  assert(h.tx.auth==1&&h.tx.assoc==1&&h.tx.eapol2==1);
  assert(m.join_tx_count==3&&m.command_count==5&&m.tx_count==8);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=34 R=01 C=11 X=17 F=03 E=00 H=00 J=0C04000000",
   "WPA2 JOIN REJECTED","JOIN EAPOL3 WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
 /* Authentication timeout: 4 retries, 5 auth sends, failed stage AUTH_WAIT. */
 {
  struct join_harness h;struct wait_plan plan={.auth_timeout=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_TIMEOUT);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_TIMEOUT);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_AUTH_WAIT);
  assert(h.tx.auth==5&&m.join_tx_count==5&&m.command_count==4&&m.tx_count==9);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=33 R=01 C=11 X=17 F=03 E=00 H=00 J=0602000000",
   "WPA2 JOIN TIMED OUT","JOIN AUTH WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
 /* ADD_STA firmware refusal: command reply is REFUSED, not a queue fault. */
 {
  struct join_harness h;struct wait_plan plan={0};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  m.refuse_add_sta=1;
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_REJECTED);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_REJECTED);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_ADD_STA);
  assert(m.join_tx_count==0&&m.command_count==3&&m.tx_count==3);
  assert(m.command_replies==3&&m.rx_closed==4&&fixture_rx.next==4);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=34 R=01 C=11 X=17 F=03 E=00 H=00 J=0301000000",
   "WPA2 JOIN REJECTED","JOIN ADD STATION","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  assert(m.pci_contained==0&&!m.contained&&m.guard_failures==0);
  close_join(&h);
 }
}
static void test_dhcp_failure_paths(void){
 /* No DHCP reply: 4 retries, 5 discovers, exact report. */
 {
  struct join_harness h;struct wait_plan plan={.dhcp_timeout=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_TIMEOUT);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_TIMEOUT);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_DHCP_WAIT);
  assert(h.join.dhcp.retries==4);
  assert(h.tx.auth==1&&h.tx.assoc==1&&h.tx.eapol2==1&&h.tx.eapol4==1);
  assert(h.tx.dhcp==5&&m.join_tx_count==9&&m.command_count==8&&m.tx_count==17);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=33 R=01 C=11 X=17 F=03 E=00 H=00 J=1202000000",
   "WPA2 JOIN TIMED OUT","JOIN DHCP WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
 /* DHCP NAK fails immediately with no retry. */
 {
  struct join_harness h;struct wait_plan plan={.dhcp_nak=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_REJECTED);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_BAD_FRAME);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_DHCP_WAIT);
  assert(h.join.dhcp.retries==0&&plan.dhcp_replies==1);
  assert(h.tx.dhcp==1&&m.join_tx_count==5&&m.command_count==8&&m.tx_count==13);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=34 R=01 C=11 X=17 F=03 E=00 H=00 J=1203000000",
   "WPA2 JOIN REJECTED","JOIN DHCP WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
}
static void test_dns_failure_paths(void){
 /* No DNS reply: 4 retries, 5 queries, DNS_WAIT is reported. */
 {
  struct join_harness h;struct wait_plan plan={.dns_timeout=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_TIMEOUT);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_TIMEOUT);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_DNS_WAIT);
  assert(h.join.dns.retries==4&&plan.dhcp_replies==2);
  assert(h.tx.auth==1&&h.tx.assoc==1&&h.tx.eapol2==1&&h.tx.eapol4==1);
  assert(h.tx.dhcp==2&&h.tx.dns==5);
  assert(m.join_tx_count==11&&m.command_count==8&&m.tx_count==19);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=33 R=01 C=11 X=17 F=03 E=00 H=00 J=1402000000",
   "WPA2 JOIN TIMED OUT","JOIN DNS WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
 /* NXDOMAIN/bad reply fails immediately and reports BAD_FRAME/REJECTED. */
 {
  struct join_harness h;struct wait_plan plan={.dns_nxdomain=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,0);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_REJECTED);
  assert(h.join.step==IWL_JOIN_FAILED&&h.join.error==IWL_JOIN_ERR_BAD_FRAME);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_DNS_WAIT);
  assert(h.join.dns.retries==0&&h.tx.dns==1);
  assert(m.join_tx_count==7&&m.command_count==8&&m.tx_count==15);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=34 R=01 C=11 X=17 F=03 E=00 H=00 J=1403000000",
   "WPA2 JOIN REJECTED","JOIN DNS WAIT","NO UPDATE ACTION",
   "NO USB STAGE / ACTIVE UNCHANGED");
  close_join(&h);
 }
}
static void test_update_failure_paths(void){
 const char*not_staged="WPA2 JOIN + UPDATE NOT STAGED";
 const char*note="NO USB STAGE / ACTIVE UNCHANGED";
 const char*detail="JOIN COMPLETE";
 /* Update DNS timeout: join stays DONE with update status DNS/stage DNS. */
 {
  struct join_harness h;struct wait_plan plan={.update_dns_timeout=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,1);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_DONE);
  assert(h.join.step==IWL_JOIN_DONE&&h.join.error==IWL_JOIN_ERR_NONE);
  assert(iwl8265_join_reported_stage(&h.join)==IWL_JOIN_DONE);
  assert(h.join.update_status==WU_DNS_FAILED&&h.join.update_stage==WU_STAGE_DNS);
  assert(h.join.update_dns.retries==4&&plan.dhcp_replies==2);
  assert(h.tx.update_dns==5&&h.tx.update_tcp==0);
  assert(m.join_tx_count==13&&m.command_count==8&&m.tx_count==21);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00060200",
   not_staged,detail,"UPDATE HOST DNS FAILED",note);
  close_join(&h);
 }
 /* Update DNS bad response: one send, no retries, same join result. */
 {
  struct join_harness h;struct wait_plan plan={.update_dns_nxdomain=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,1);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_DONE);
  assert(h.join.step==IWL_JOIN_DONE&&h.join.error==IWL_JOIN_ERR_NONE);
  assert(h.join.update_status==WU_DNS_FAILED&&h.join.update_stage==WU_STAGE_DNS);
  assert(h.join.update_dns.retries==0&&h.tx.update_dns==1);
  assert(m.join_tx_count==9&&m.command_count==8&&m.tx_count==17);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00060200",
   not_staged,detail,"UPDATE HOST DNS FAILED",note);
  close_join(&h);
 }
 /* Update TCP timeout: 4 retries, 5 SYNs, stage stays TCP_SYN. */
 {
  struct join_harness h;struct wait_plan plan={.update_tcp_timeout=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,1);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_DONE);
  assert(h.join.step==IWL_JOIN_DONE&&h.join.error==IWL_JOIN_ERR_NONE);
  assert(h.join.update_status==WU_TIMEOUT&&h.join.update_stage==WU_STAGE_TCP_SYN);
  assert(h.join.update.retries==4&&h.tx.update_dns==1&&h.tx.update_tcp==5);
  assert(m.join_tx_count==14&&m.command_count==8&&m.tx_count==22);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00080300",
   not_staged,detail,"UPDATE FETCH TIMED OUT",note);
  close_join(&h);
 }
 /* Update TCP RST: 4 restarts, 5 SYNs, then WU_TCP_FAILED. */
 {
  struct join_harness h;struct wait_plan plan={.update_tcp_rst=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,1);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_DONE);
  assert(h.join.step==IWL_JOIN_DONE&&h.join.error==IWL_JOIN_ERR_NONE);
  assert(h.join.update_status==WU_TCP_FAILED&&h.join.update_stage==WU_STAGE_TCP_SYN);
  assert(h.join.update.restarts==4&&plan.update_tcp_tx_frames==5);
  assert(h.tx.update_dns==1&&h.tx.update_tcp==5);
  assert(m.join_tx_count==14&&m.command_count==8&&m.tx_count==22);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00070300",
   not_staged,detail,"UPDATE TCP FAILED",note);
  close_join(&h);
 }
 /* Update HTTP 404: SYN, ACK, GET; status refusal at HTTP_HEADER stage. */
 {
  struct join_harness h;struct wait_plan plan={.update_http_404=1};
  begin_join(&h,FIX_PASS,sizeof FIX_PASS,1);
  const enum iwl_runtime_result rr=drive_join(&h,&plan);
  assert(rr==IWL_RT_JOIN_ACTIVE_DONE);
  assert(h.join.step==IWL_JOIN_DONE&&h.join.error==IWL_JOIN_ERR_NONE);
  assert(h.join.update_status==WU_HTTP_ERROR&&h.join.update_stage==WU_STAGE_HTTP_HEADER);
  assert(h.join.update.retries==0&&h.join.update.restarts==0);
  assert(plan.http_synack_sent==1&&h.tx.update_dns==1&&h.tx.update_tcp==3);
  assert(m.join_tx_count==12&&m.command_count==8&&m.tx_count==20);
  struct native_init_report r;
  join_report(&r,rr,&h.join,11,IWL_FH_SECTION,IWL_FH_DOORBELL|IWL_FH_CSR_SEEN);
  check_report(&r,
   "VORA-INIT6 T=43 P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00090600",
   not_staged,detail,"UPDATE HTTP STATUS REFUSED",note);
  close_join(&h);
 }
}
/* Path 5: DMA/DMAR guard trips before BME and containment after BME. */
static void test_dma_guard_trips(void){
 const char*safety="STARTUP STOPPED AT SAFETY CHECK";
 /* Active DMAR refuses BME after RX prime; arm cannot retry. */
 model_reset_only();
 dmar_enabled=1;dmar_gsts=1u<<31;
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 uint32_t index=0;
 assert(iwl8265_init_rx_publish(&fixture_rx,&index)&&index==8);
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 assert(iwl8265_fh_prime_receive(&fh,&fixture_layout));
 assert(m.pci_command==0x0402&&m.bme_enables==0&&!link.held);
 link.stage=IWL_LINK_RX_POINTERS;
 assert(!iwl8265_link_arm(&link,WARM_BUS));
 assert(link.stage==IWL_LINK_DMA_POLICY&&!link.armed&&m.bme_enables==0);
 assert(m.tx_count==0&&m.command_count==0&&m.join_tx_count==0);
 assert(m.pci_command==0x0402&&link.kw_written);
 const unsigned logs=m.log_count;
 assert(!iwl8265_link_arm(&link,WARM_BUS)); /* gated: no retry, no new I/O */
 assert(m.log_count==logs&&m.bme_enables==0);
 assert(iwl8265_link_release(&link));
 assert(link.stopped&&m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0&&!m.contained);
 struct native_init_report r=startup_report(IWL_BOOT_START_FAILED,link.stage);
 assert(r.stage==IWL_LINK_DMA_POLICY);
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=09 A=04 R=01 C=00 X=00 F=00 E=00 H=00 J=0000000000",
  safety,"LIVE DMA CHECK","NO UPDATE ACTION","NO USB STAGE / ACTIVE UNCHANGED");
 assert(!native_init_quarantined(&r));
 /* A bad TX descriptor after BME trips containment; no retry is allowed. */
 struct queue_set qs;
 open_queue(&qs,0);
 assert(m.pci_command==0x0406&&m.bme_enables==1&&m.tx_count==0&&m.command_count==0);
 m.corrupt_tx_descriptor=1;
 assert(!iwl8265_cmd_hw_issue(&qs.hw));
 assert(qs.hw.phase==IWL_CMD_HW_FAILED&&qs.hw.contained==1);
 assert(m.faults==IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);
 assert(m.pci_contained==1&&m.contained==1&&m.epoch_valid==0);
 assert(m.pci_command==0x0402&&(m.cfg[1]&0xffffu)==0x0402);
 assert(link.stopped&&!link.armed&&m.bme_enables==1);
 assert(m.tx_count==0&&m.command_count==0&&m.join_tx_count==0);
 const unsigned after_contain=m.log_count;
 assert(iwl8265_cmd_hw_poll(&qs.hw)==IWL_NVM_ERROR);
 assert(!iwl8265_cmd_hw_issue(&qs.hw));
 assert(!iwl8265_link_enter(&link)&&!iwl8265_link_release(&link));
 assert(m.log_count==after_contain&&m.bme_enables==1&&m.pci_contained==1);
 memset(&r,0,sizeof r);
 r.pci=IWL_NATIVE_WINDOW_READY;r.dma=DMAR_IDENTITY;r.timer=WIFI_TIME_PM;
 r.result=IWL_BOOT_QUARANTINED;r.stage=IWL_LINK_COMMAND;r.ran=1;
 r.chunks=11;r.transfer=IWL_FH_SECTION;
 r.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN;r.emergency=1;
 assert(native_init_quarantined(&r));
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=22 A=11 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000010",
  "SHUTDOWN UNCERTAIN","SAFE SHUTDOWN NOT VERIFIED",
  "DMA QUARANTINE - POWER OFF","NO USB STAGE / ACTIVE UNCHANGED");
}
/* Path 6: rfkill blocks the radio before BME and in the ALIVE reply. */
static void test_rfkill_paths(void){
 const char*safety="STARTUP STOPPED AT SAFETY CHECK";
 model_reset_only();
 iwl8265_model_set_rf_kill(&m,1);
 assert(!iwl8265_link_prepare(&link,&lio,PHY_SKU));
 assert(link.stage==IWL_LINK_RF_BLOCKED&&!link.armed&&!link.attempted&&!link.kw_written);
 assert(m.pci_command==0x0402&&m.bme_enables==0&&m.tx_count==0&&m.command_count==0);
 assert(m.join_tx_count==0);
 assert(iwl8265_link_release(&link));
 assert(link.stopped&&m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0&&!m.contained);
 struct native_init_report r=startup_report(IWL_BOOT_START_FAILED,link.stage);
 assert(r.stage==IWL_LINK_RF_BLOCKED);
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=07 A=04 R=01 C=00 X=00 F=00 E=00 H=00 J=0000000000",
  safety,"RADIO SWITCH BLOCKED","NO UPDATE ACTION","NO USB STAGE / ACTIVE UNCHANGED");
 /* Firmware ALIVE with radio blocked is preserved as a distinct result. */
 fixture_start_rx();
 m.alive_radio_blocked=1;
 assert(synthetic_upload(upload_pattern,sizeof upload_pattern,0x404000));
 assert(m.alive_sent&&m.rx_closed==1);
 struct iwl8265_command cmd;
 memset(&cmd,0,sizeof cmd);
 struct iwl8265_fw_profile profile={.phy_sku=PHY_SKU,.dqa=1,
  .nvm_version=3,.command_queue=0};
 struct iwl8265_init_command_buffers cb={txmem,nvm,IWL_CMD_ARENA_BYTES,
  IWL_NVM_LIMIT,TX_BUS};
 struct scd_reader reader;
 assert(iwl8265_init_rx_open_live_commands(&fixture_rx,&cmd,&profile,SRAM_LO,SRAM_HI,
  &cb,read_live_scd,&reader)==-1);
 assert(fixture_rx.alive==IWL8265_ALIVE_RADIO_BLOCKED);
 assert(!fixture_rx.valid&&!fixture_rx.command);
 assert(iwl8265_init_alive_result(fixture_rx.alive)==IWL_INIT_RADIO_BLOCKED);
 assert(iwl8265_init_alive_result(IWL8265_ALIVE_ERROR)==IWL_INIT_INVALID_ALIVE);
 assert(native_init_command_result(IWL_INIT_RADIO_BLOCKED)==IWL_BOOT_RX_RADIO_BLOCKED);
 assert(native_init_command_result(IWL_INIT_INVALID_ALIVE)==IWL_BOOT_BAD_RX);
 assert(m.tx_count==0&&m.command_count==0&&m.join_tx_count==0);
 assert(m.pci_command==0x0406&&m.bme_enables==1&&m.pci_contained==0);
 memset(&r,0,sizeof r);
 r.pci=IWL_NATIVE_WINDOW_READY;r.dma=DMAR_IDENTITY;r.timer=WIFI_TIME_PM;
 r.result=IWL_BOOT_RX_RADIO_BLOCKED;
 r.stage=native_init_stage_for_result(r.result,IWL_LINK_WAIT_REPLY);
 r.ran=1;r.chunks=11;r.transfer=IWL_FH_SECTION;
 r.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN;
 assert(r.stage==IWL_LINK_WAIT_REPLY);
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=13 A=09 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000",
  "FIRMWARE REPLY - RADIO BLOCKED","WAITING FOR ALIVE","NO UPDATE ACTION",
  "NO USB STAGE / ACTIVE UNCHANGED");
 assert(iwl8265_fh_stop(&fh));
 assert(fh.closed&&m.pci_command==0x0002&&m.faults==0&&m.guard_failures==0);
}
/* Path 7: receive pointer stop/prime ordering failures. */
static void test_rx_pointer_paths(void){
 const char*safety="STARTUP STOPPED AT SAFETY CHECK";
 /* Stuck receiver: one stop write, zero pointer writes, no retries. */
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_init_rx_prepare(&fixture_rx,rxmem,sizeof rxmem,RX_BUS));
 assert(iwl8265_init_rx_stage(&fixture_rx));
 uint32_t index=0;
 assert(iwl8265_init_rx_publish(&fixture_rx,&index)&&index==8);
 fixture_layout=(struct iwl8265_rx_layout){fixture_rx.descriptor_reg,
  fixture_rx.status_reg,index,0};
 iwl8265_model_set_leftover_rx(&m,1);
 iwl8265_model_clear_log(&m);
 link.stage=IWL_LINK_RX_POINTERS;
 assert(!iwl8265_fh_prime_receive(&fh,&fixture_layout));
 assert(m.rx_stops==1&&m.rx_pointer_writes==0);
 assert(m.rx_descriptor_reg==0&&m.rx_status_reg==0);
 assert(m.regs[0x1bc4/4]==0&&m.regs[0x1bc0/4]==0&&m.regs[0x1bc8/4]==0);
 assert(m.rx_config==0&&(m.rx_status&(1u<<24))==0);
 unsigned stops=0;
 for(unsigned i=0;i<m.log_count;i++){
  const uint32_t reg=m.log[i].reg;
  assert(reg!=0x1bc0&&reg!=0x1bc4&&reg!=0x1bc8&&reg!=0x1bcc&&
         reg!=0x1c08&&reg!=0x1c10);
  if(reg==0x1c00&&m.log[i].value==0)stops++;
 }
 assert(stops==1);
 assert(!link.held&&m.pci_command==0x0402&&m.bme_enables==0);
 assert(m.tx_count==0&&m.command_count==0&&m.join_tx_count==0);
 assert(m.faults==0&&m.guard_failures==0&&m.pci_contained==0);
 assert(iwl8265_link_release(&link));
 assert(link.stopped&&link.stage==IWL_LINK_RX_POINTERS);
 assert(m.pci_command==0x0002&&m.regs[0x197c/4]==0x01f00000u);
 struct native_init_report r=startup_report(IWL_BOOT_START_FAILED,link.stage);
 assert(r.stage==IWL_LINK_RX_POINTERS);
 check_report(&r,
  "VORA-INIT6 T=43 P=10 D=01 L=18 A=04 R=01 C=00 X=00 F=00 E=00 H=00 J=0000000000",
  safety,"RX POINTERS / BME OFF","NO UPDATE ACTION",
  "NO USB STAGE / ACTIVE UNCHANGED");
 /* Pointer arriving before the receiver is stopped is rejected, not latched. */
 model_reset_only();
 assert(iwl8265_link_prepare(&link,&lio,PHY_SKU));
 m.link=&link;
 assert(iwl8265_link_enter(&link));
 iwl8265_model_set_leftover_rx(&m,0);
 iwl8265_model_clear_log(&m);
 assert(!iwl8265_model_mmio_write(&m,0x1bc4,(uint32_t)(RX_BUS>>8)));
 assert(m.faults&IWL8265_MODEL_FAULT_RX_POINTER_ORDER);
 assert(m.rx_pointer_writes==0&&m.rx_descriptor_reg==0&&m.regs[0x1bc4/4]==0);
 assert(iwl8265_model_mmio_write(&m,0x1c00,0));
 assert(iwl8265_model_mmio_write(&m,0x1bc4,(uint32_t)(RX_BUS>>8)));
 assert(m.rx_descriptor_reg==(uint32_t)(RX_BUS>>8));
 assert(iwl8265_link_leave(&link));
 assert(iwl8265_link_release(&link));
 assert(m.pci_command==0x0002&&m.pci_contained==0&&!m.contained);
}
int main(void){
 test_scan_finds_nothing();
 test_join_failure_paths();
 test_dhcp_failure_paths();
 test_dns_failure_paths();
 test_update_failure_paths();
 test_dma_guard_trips();
 test_rfkill_paths();
 test_rx_pointer_paths();
 puts("PASS: model-driven 8265 failure paths (scan, join, DHCP, DNS, update, DMA, rfkill, RX pointers)");
 return 0;
}
