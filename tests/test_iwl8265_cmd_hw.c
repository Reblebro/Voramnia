#include "iwl8265_init_session.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SCD 0x804000u
#define TX_BUS 0xe20000000ull
#define RX_BUS 0xe30000000ull
#define BC_BUS 0xe40000000ull
enum { SCD_REG=0xa02c00, EPOCH=819, TX_KICK=0x460, TX7=0x1de0, RX_POST=0x1bc8 };
static _Alignas(4096) uint8_t rx[IWL_INIT_RX_BYTES],tx[IWL_CMD_ARENA_BYTES],bc[IWL_CMD_BC_BYTES];
static uint8_t nvm[IWL_NVM_LIMIT],firmware[2432528];
static struct iwl8265_fw_profile profile={.dqa=1,.nvm_version=3};
static struct iwl8265_init_rx r;
static struct iwl8265_command c;
static struct iwl8265_cmd_hw q;
static struct iwl8265_cmd_bus bus;
static struct fake {
 uint32_t mmio[8192/4],prph[0x400/4],sram[IWL_CMD_SCD_END/4];
 unsigned held,good,contained,writes,kicks,sent,flush,to_cpu,stuck,uncertain,route_loss,abort_fails;
 unsigned stop_waits,rx_post_changes,read_scd_count,fail_scd,allow_cal;
 uint32_t rprph,wprph,rsram,wsram;
} f;
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void w16(uint8_t*p,unsigned w){p[0]=(uint8_t)w;p[1]=(uint8_t)(w>>8);}
static void w32(uint8_t*p,uint32_t w){w16(p,w);w16(p+2,w>>16);}
static int guard(void*ctx,uint64_t epoch){assert(ctx==&f);return f.good&&epoch==EPOCH;}
static int hold(void*ctx,uint64_t epoch){assert(guard(ctx,epoch)&&!f.held);f.held=1;return 1;}
static int release(void*ctx){assert(ctx==&f&&f.good&&f.held);f.held=0;return 1;}
static uint32_t*reg(enum iwl_cmd_space s,uint32_t a){
 assert(f.held&&f.good&&!(a&3u));
 if(s==IWL_CMD_MMIO){assert(a<sizeof f.mmio);return f.mmio+a/4;}
 if(s==IWL_CMD_PRPH){assert(a>=SCD_REG&&a-SCD_REG<sizeof f.prph);return f.prph+(a-SCD_REG)/4;}
 assert(s==IWL_CMD_SRAM&&a>=SCD&&a-SCD<sizeof f.sram);return f.sram+(a-SCD)/4;
}
static int read(void*ctx,enum iwl_cmd_space s,uint32_t a,uint32_t*v){
 assert(ctx==&f);
 if(s==IWL_CMD_MMIO&&a==0x1eb0){
  assert(f.held&&f.good&&!f.mmio[TX7/4]);
  *v=!f.stuck&&f.stop_waits>=2?0x80800000u:0;return 1;
 }
 *v=*reg(s,a);return 1;
}
static int write(void*ctx,enum iwl_cmd_space s,uint32_t a,uint32_t v){
 assert(ctx==&f);
 uint32_t*p=reg(s,a);
 f.writes++;
 if(s==IWL_CMD_PRPH&&a==SCD_REG+0x10c){
  *p=v&31u;return 1; /* write selector bits are not status bits */
 }
 if(s==IWL_CMD_MMIO&&a>=0x1d00&&a<=0x1de0)assert(a==TX7&&(!v||v==0x80000008u));
 if(s==IWL_CMD_MMIO&&a==RX_POST){
  assert(v==f.mmio[RX_POST/4]+8u&&f.flush>f.sent);f.rx_post_changes++;
 }
 if(s==IWL_CMD_MMIO&&a==TX_KICK){
  f.prph[0x18/4]=v;
  if(v){
   const uint8_t*wire=tx+IWL_CMD_RING_BYTES+(size_t)(v-1)*IWL_CMD_STRIDE;
   assert(v==f.kicks+1&&le16(wire+2)==v-1&&!wire[1]);
   if(!f.allow_cal||v<=7)assert(wire[0]==0x88&&!wire[4]&&!wire[5]);
   else {
    const uint8_t *tfd=tx+(size_t)(v-1)*IWL_CMD_TFD_BYTES;
    const unsigned size=le16(tfd+8)>>4;
    if(v==8){
     assert(wire[0]==0x98&&size==8&&le16(wire+4)==3&&!le16(wire+6));
    }else{
     assert(v==9&&wire[0]==0x6a&&size==16);
     assert((le16(wire+4)|(uint32_t)le16(wire+6)<<16)==profile.phy_sku);
     assert((le16(wire+8)|(uint32_t)le16(wire+10)<<16)==profile.init_cal.flow);
     assert((le16(wire+12)|(uint32_t)le16(wire+14)<<16)==profile.init_cal.event);
    }
   }
   assert(f.prph[0x10/4]==0x80&&f.prph[0x254/4]==1&&f.mmio[TX7/4]==0x80000008u);
   assert(f.flush>f.sent);f.sent=f.flush;f.kicks++;
   if(f.route_loss)f.good=0;
   if(f.uncertain)return 0; /* posted write can still reach hardware */
  }
 }
 *p=v;return 1;
}
static int sync(void*ctx,enum iwl_cmd_sync d){
 assert(ctx==&f&&f.good);
 if(d==IWL_CMD_TO_DEVICE){assert(f.held);f.flush++;}
 else{assert(!f.held);f.to_cpu++;}
 return 1;
}
static int delay(void*ctx,unsigned us){assert(ctx==&f&&f.held&&us==10);f.stop_waits++;return 1;}
static int contain(void*ctx,uint64_t epoch){
 assert(ctx==&f&&epoch==EPOCH&&!f.contained);
 f.contained++;f.good=0;return !f.abort_fails;
}
static int raw_read(void*ctx,uint32_t a,uint32_t*v){
 switch(a){
 case 0x450:
  if(f.rprph==SCD_REG){
   f.read_scd_count++;
   if(f.fail_scd){f.good=0;return 0;}
  }
  return read(ctx,IWL_CMD_PRPH,f.rprph,v);
 case 0x41c:return read(ctx,IWL_CMD_SRAM,f.rsram,v);
 default:return read(ctx,IWL_CMD_MMIO,a,v);
 }
}
static int raw_write(void*ctx,uint32_t a,uint32_t v){
 assert(ctx==&f&&f.held&&f.good);
 switch(a){
 case 0x444:case 0x448:
  assert((v>>24)==3);
  if(a==0x444)f.wprph=(v&0xfffffu)|0x00a00000u;
  else f.rprph=(v&0xfffffu)|0x00a00000u;
  return 1;
 case 0x410:f.wsram=v;return 1;
 case 0x40c:f.rsram=v;return 1;
 case 0x44c:return write(ctx,IWL_CMD_PRPH,f.wprph,v);
 case 0x418:return write(ctx,IWL_CMD_SRAM,f.wsram,v);
 default:return write(ctx,IWL_CMD_MMIO,a,v);
 }
}
static const struct iwl8265_cmd_bar bar={&f,guard,hold,release,raw_read,raw_write,sync,delay,contain};
static struct iwl8265_init_command_buffers b={tx,nvm,sizeof tx,sizeof nvm,TX_BUS};
static void fixture(void){
 memset(&f,0,sizeof f);f.good=1;f.prph[0]=SCD;
 memset(&q,0,sizeof q);memset(bc,0xa5,sizeof bc);
 assert(!iwl8265_cmd_bus_bind(&bus,&bar,EPOCH,SCD,SCD-0x1000,SCD+0x600));
 assert(iwl8265_cmd_bus_bind(&bus,&bar,EPOCH,SCD,SCD-0x1000,SCD+0x1000));
 assert(iwl8265_init_rx_prepare(&r,rx,sizeof rx,RX_BUS)&&iwl8265_init_rx_stage(&r));
 uint32_t index=0;assert(iwl8265_init_rx_publish(&r,&index)&&index==8);
 f.mmio[RX_POST/4]=index;
 uint8_t*p=rx+4096;
 p[0]=68;p[4]=1;p[7]=0x80;w16(p+8,0xcafe);w32(p+48,SCD);w32(p+128,0x55550000);
 w16(rx+IWL_RX_STATUS,1);
 assert(iwl8265_init_rx_open_commands(&r,&c,&profile,SCD,SCD-0x1000,SCD+0x1000,&b)==1);
}
static int open_hw(void){return iwl8265_cmd_hw_open(&q,&bus.io,&r,EPOCH,bc,sizeof bc,BC_BUS);}
static void reply(unsigned bytes,unsigned empty){
 const uint8_t*wire=tx+IWL_CMD_RING_BYTES+(size_t)(f.kicks-1)*IWL_CMD_STRIDE;
 uint8_t*p=rx+(size_t)(r.next+1)*4096;
 w32(p,12+bytes);memcpy(p+4,wire,4);w16(p+8,le16(wire+8));w16(p+10,bytes);
 w16(p+12,le16(wire+6));w16(p+14,empty);memset(p+16,0x43,bytes);
 w32(p+((16+bytes+63)&~63u),0x55550000);
 f.prph[0x68/4]=f.kicks;w16(rx+IWL_RX_STATUS,r.next+1);
}
/* Integrated boot-to-board fixture uses the same raw BAR mock as the
   individual scheduler tests, and the genuine pinned upload bytes. */
enum session_case {
 SESSION_GOOD, SESSION_BAD_BUS, SESSION_BAD_CPU, SESSION_WAIT_ALIVE, SESSION_DROP_REPLY,
 SESSION_SCD_MISMATCH, SESSION_SCD_UNCERTAIN, SESSION_BAD_BOARD, SESSION_BAD_CLOCK,
 SESSION_LATE_REPLY, SESSION_DOORBELL_UNKNOWN, SESSION_STUCK_QUEUE,
 SESSION_STOP_FAILED, SESSION_RELEASE_FAILED,SESSION_CAL_OK,
 SESSION_CAL_COMPLETE_BEFORE_ACK,SESSION_CAL_BAD_ACK,SESSION_CAL_MISSING_RECORD,
 SESSION_CAL_TIMEOUT,SESSION_CAL_STOP_FAILED
};
#define STAGE_BUS 0xe50000000ull
static _Alignas(4096) uint8_t staging[IWL8265_CHUNK_MAX];
static struct iwl8265_init_session session;
static struct {
 unsigned scenario,prepared,exposed,started,chunks,cpu,sections,rx_pages,answered,
          waits,ticks,stopped,released,late,duration,notes;
} integrated;
static int ses_prepare(void*ctx,struct iwl8265_init_windows*w){
 assert(ctx==&f&&!integrated.prepared++&&!f.writes);
 *w=(struct iwl8265_init_windows){
  {rx,RX_BUS,sizeof rx},{staging,STAGE_BUS,sizeof staging},
  {tx,integrated.scenario==SESSION_BAD_BUS?RX_BUS:TX_BUS,sizeof tx},
  {integrated.scenario==SESSION_BAD_CPU?staging:bc,BC_BUS,sizeof bc}
 };
 return 1;
}
static int ses_expose(void*ctx){
 assert(ctx==&f&&integrated.prepared&&!integrated.exposed++&&!f.writes);return 1;
}
static int ses_release(void*ctx,int quiet){
 assert(ctx==&f&&quiet&&!integrated.released++&&!f.contained);
 assert(!integrated.exposed||integrated.stopped);
 if(integrated.scenario==SESSION_RELEASE_FAILED)return 0;
 integrated.exposed=0;
 return 1;
}
static int ses_preflight(void*ctx){
 assert(ctx==&f&&!integrated.prepared&&!f.writes);return 1;
}
static int ses_start(void*ctx,const struct iwl8265_rx_layout*layout){
 assert(ctx==&f&&integrated.exposed&&!integrated.started++);
 assert(layout->posted==8&&layout->descriptor_reg==RX_BUS>>8&&layout->status_reg==(RX_BUS+IWL_RX_STATUS)>>4);
 const uint8_t*d=rx;
 for(unsigned i=0;i<8;i++){
  const uint32_t a=le16(d+4*i)|(uint32_t)le16(d+4*i+2)<<16;
  assert(a==(RX_BUS+(i+1)*4096)>>8);
 }
 f.mmio[RX_POST/4]=layout->posted;
 integrated.cpu=1;
 return 1;
}
static int ses_transfer(void*ctx,const struct iwl8265_chunk*c,
 const struct iwl8265_fh_write*w,uint32_t*ack){
 assert(ctx==&f&&integrated.started&&c->cpu==integrated.cpu);
 assert(c->ticket==++integrated.chunks&&w[2].value==(uint32_t)STAGE_BUS&&
        !memcmp(staging,firmware+c->source,c->length));
 *ack=c->ticket;
 return 1;
}
static int ses_section(void*ctx,unsigned cpu,unsigned count){
 assert(ctx==&f&&cpu==integrated.cpu&&count==++integrated.sections);return 1;
}
static int ses_cpu_done(void*ctx,unsigned cpu){
 assert(ctx==&f&&cpu==integrated.cpu++&&integrated.sections==(cpu==1?5u:4u));
 integrated.sections=0;return 1;
}
static int ses_wait_begin(void*ctx,unsigned us){
 assert(ctx==&f&&integrated.cpu==3&&!f.held);
 assert((!integrated.waits&&us==IWL_FW_ALIVE_US)||
        (integrated.waits&&(us==IWL_INIT_REPLY_US||(f.allow_cal&&us==IWL_INIT_CAL_US))));
 integrated.duration=us;
 integrated.ticks=integrated.late=0;integrated.waits++;return 1;
}
static enum iwl_wait_state ses_wait_poll(void*ctx,int force){
 assert(ctx==&f&&force&&!f.held);
 if(integrated.scenario==SESSION_BAD_CLOCK&&f.kicks==2&&integrated.ticks==1)return IWL_WAIT_CLOCK;
 if(integrated.scenario==SESSION_LATE_REPLY&&f.kicks==7&&integrated.ticks==2&&integrated.late++)return IWL_WAIT_TIMEOUT;
 const unsigned timeout=integrated.duration;
 return integrated.ticks*IWL_FW_ALIVE_STEP>=timeout?IWL_WAIT_TIMEOUT:IWL_WAIT_READY;
}
static void ses_packet(unsigned bytes){
 const unsigned cursor=integrated.rx_pages++;
 assert(integrated.rx_pages<=f.mmio[RX_POST/4]);
 uint8_t*p=rx+(size_t)(cursor+1)*4096;
 if(!cursor){
  p[0]=68;p[4]=1;p[7]=0x80;w16(p+8,0xcafe);w32(p+48,SCD);w32(p+128,0x55550000u);
 }else{
  const uint8_t*wire=tx+IWL_CMD_RING_BYTES+(size_t)(f.kicks-1)*IWL_CMD_STRIDE;
  w32(p,12+bytes);memcpy(p+4,wire,4);w16(p+8,le16(wire+8));
  w16(p+10,bytes);w16(p+12,le16(wire+6));w16(p+14,!bytes);
  memset(p+16,0,bytes);
  switch(le16(wire+6)){
  case 1:w32(p+16,integrated.scenario==SESSION_BAD_BOARD?3:0xe39);break;
  case 3:if(!le16(wire+8))w16(p+16,0x101);else w16(p+16+0x507*2-2048,1);break;
  case 12:w32(p+16,0x33000000);w32(p+20,3);break;
  }
  w32(p+((16+bytes+63)&~63u),0x55550000u);
  f.prph[0x68/4]=f.kicks;
 }
 w16(rx+IWL_RX_STATUS,integrated.rx_pages);
}
static uint8_t *cal_page(void){
 assert(integrated.rx_pages<f.mmio[RX_POST/4]);
 return rx+(size_t)(++integrated.rx_pages)*4096;
}
static void cal_closed(void){w16(rx+IWL_RX_STATUS,integrated.rx_pages);}
static void cal_ack(uint8_t*p,unsigned opcode,unsigned seq){
 w32(p,4);p[4]=(uint8_t)opcode;w16(p+6,seq);w32(p+64,0x55550000);
}
static void cal_note(unsigned type,unsigned group){
 uint8_t*p=cal_page();
 const unsigned bytes=type==5?6:2;
 w32(p,8+bytes);p[4]=0x6b;w16(p+6,0x8000);
 w16(p+8,type);w16(p+10,bytes);w16(p+12,group);w32(p+64,0x55550000);
 cal_closed();
}
static int cal_rx(void){
 if(f.kicks==8&&integrated.ticks==2){
  uint8_t*p=cal_page();
  cal_ack(p,0x88,6); /* A stale NVM reply in the same DMA page is ignored. */
  cal_ack(p+64,integrated.scenario==SESSION_CAL_BAD_ACK?0x6a:0x98,7);
  f.prph[0x68/4]=8;cal_closed();
 }
 if(f.kicks==9){
  const int early=integrated.scenario==SESSION_CAL_COMPLETE_BEFORE_ACK;
  if(!early&&integrated.ticks==2){
   cal_ack(cal_page(),0x6a,8);f.prph[0x68/4]=9;cal_closed();
  }
  if(integrated.scenario==SESSION_CAL_TIMEOUT)return 1;
  if(integrated.ticks<3)return 1;
  const unsigned n=integrated.notes++;
  if(integrated.scenario==SESSION_CAL_MISSING_RECORD&&n==2){
   uint8_t*p=cal_page();w32(p,4);p[4]=4;w16(p+6,0x8000);w32(p+64,0x55550000);cal_closed();return 1;
  }
  if(n==0)cal_note(1,0x1234);
  else if(n==1)cal_note(2,0x4321);
  else if(n<4)cal_note(4,3-n);
  else if(n<20)cal_note(5,19-n);
  else if(n==20){
   uint8_t*p=cal_page();w32(p,4);p[4]=4;w16(p+6,0x8000);w32(p+64,0x55550000);
   if(early){cal_ack(p+64,0x6a,8);f.prph[0x68/4]=9;}
   cal_closed();
  }
 }
 return 1;
}
static int ses_sync(void*ctx,unsigned us){
 assert(ctx==&f&&us==IWL_FW_ALIVE_STEP&&integrated.waits&&!f.held);
 integrated.ticks++;
 if(f.kicks>7)return cal_rx();
 if(!f.kicks){
  if(integrated.ticks==2&&integrated.scenario!=SESSION_WAIT_ALIVE)ses_packet(0);
 }else if(f.kicks>integrated.answered&&integrated.ticks==2&&
          !(integrated.scenario==SESSION_DROP_REPLY&&f.kicks==3)){
  const unsigned lengths[]={4,2048,528,0,22,0,8};
  assert(f.kicks==integrated.answered+1&&f.kicks<=sizeof lengths/sizeof lengths[0]);
  ses_packet(lengths[integrated.answered++]);
 }
 return 1;
}
static int ses_stop(void*ctx){
 assert(ctx==&f&&integrated.started&&!integrated.stopped++&&!f.held&&!f.contained);
 assert(!f.mmio[TX7/4]);
 return integrated.scenario!=SESSION_STOP_FAILED&&integrated.scenario!=SESSION_CAL_STOP_FAILED;
}
static void run_session(unsigned scenario,enum iwl_init_session_result expected){
 const struct iwl8265_boot_ops boot={
  .ctx=&f,.preflight=ses_preflight,.start_rx=ses_start,
  .transfer=ses_transfer,.section=ses_section,.cpu_done=ses_cpu_done,
  .sync_rx=ses_sync,.stop=ses_stop,.wait={ses_wait_begin,ses_wait_poll}
 };
 const struct iwl8265_init_memory memory={&f,ses_prepare,ses_expose,ses_release};
 const struct iwl8265_init_ops ops={.boot=&boot,.bar=&bar,.sram_start=SCD-0x1000,
  .sram_end=SCD+0x1000,.epoch=EPOCH,.cal_adapter=scenario>=SESSION_CAL_OK?0x095a:0};
 struct iwl8265_scan_board result={.rx20=99,.nvm_version=88};
 memset(&f,0,sizeof f);f.good=1;f.prph[0]=SCD;
 f.allow_cal=scenario>=SESSION_CAL_OK;
 f.uncertain=scenario==SESSION_DOORBELL_UNKNOWN;
 f.fail_scd=scenario==SESSION_SCD_UNCERTAIN;
 if(scenario==SESSION_SCD_MISMATCH)f.prph[0]=SCD+4;
 f.stuck=scenario==SESSION_STUCK_QUEUE;
 memset(&integrated,0,sizeof integrated);
 memset(&session,0,sizeof session);
 integrated.scenario=scenario;
 const enum iwl_init_session_result got=iwl8265_init_session_run(&session,&memory,&ops,firmware,sizeof firmware,&result);
 assert(got==expected);
 if(expected==IWL_INIT_BOARD_READY||expected==IWL_INIT_CALIBRATED)
  assert(result.nvm_version==0xe39&&result.rx20==1&&result.bands==3&&result.lar&&result.tx_ant==3&&result.rx_ant==3);
 else assert(!result.rx20&&!result.nvm_version&&!result.bands&&!result.lar&&!result.tx_ant&&!result.rx_ant);
 if(expected==IWL_INIT_DMA_UNAVAILABLE)assert(!integrated.exposed&&!f.writes&&!integrated.started);
 else assert(integrated.chunks==11);
 if(expected==IWL_INIT_QUARANTINED){
  assert(integrated.exposed);
  if(scenario==SESSION_RELEASE_FAILED)assert(integrated.stopped&&integrated.released);
  else assert(!integrated.released);
  if(scenario!=SESSION_STOP_FAILED&&scenario!=SESSION_RELEASE_FAILED&&scenario!=SESSION_CAL_STOP_FAILED)
   assert(f.contained==1&&!integrated.stopped);
 }else assert(integrated.released&&!integrated.exposed&&!f.contained);
 if(scenario==SESSION_GOOD)assert(f.kicks==7&&integrated.answered==7&&f.read_scd_count>1&&integrated.stopped);
 if(scenario==SESSION_WAIT_ALIVE)assert(!f.read_scd_count&&!f.kicks);
 if(scenario==SESSION_DROP_REPLY)assert(f.kicks==3&&integrated.answered==2);
 if(scenario==SESSION_LATE_REPLY)assert(f.kicks==7&&integrated.answered==7);
 if(scenario==SESSION_DOORBELL_UNKNOWN)assert(f.kicks==1&&!integrated.answered);
 if(expected==IWL_INIT_CALIBRATED){
  assert(f.kicks==9&&f.rx_post_changes>=3&&integrated.notes==21&&integrated.stopped);
  assert(session.calibration.phase==IWL_CAL_SEALED&&session.calibration.epoch==EPOCH&&
         session.calibration.adapter==0x095a&&session.calibration.papd==2&&session.calibration.txp==16);
 }else assert(session.calibration.phase==IWL_CAL_FAILED&&!session.calibration.used);
 for(size_t i=0;i<sizeof session.nvm;i++)assert(!session.nvm[i]);
 assert(iwl8265_init_session_run(&session,&memory,&ops,firmware,sizeof firmware,&result)==IWL_INIT_REJECTED);
}
static void sessions(void){
 run_session(SESSION_GOOD,IWL_INIT_BOARD_READY);
 run_session(SESSION_BAD_BUS,IWL_INIT_DMA_UNAVAILABLE);
 run_session(SESSION_BAD_CPU,IWL_INIT_DMA_UNAVAILABLE);
 run_session(SESSION_WAIT_ALIVE,IWL_INIT_NO_ALIVE);
 run_session(SESSION_DROP_REPLY,IWL_INIT_REPLY_TIMEOUT);
 run_session(SESSION_SCD_MISMATCH,IWL_INIT_INVALID_ALIVE);
 run_session(SESSION_SCD_UNCERTAIN,IWL_INIT_QUARANTINED);
 run_session(SESSION_BAD_BOARD,IWL_INIT_INVALID_BOARD);
 run_session(SESSION_BAD_CLOCK,IWL_INIT_COMMAND_FAILED);
 run_session(SESSION_LATE_REPLY,IWL_INIT_REPLY_TIMEOUT);
 run_session(SESSION_DOORBELL_UNKNOWN,IWL_INIT_QUARANTINED);
 run_session(SESSION_STUCK_QUEUE,IWL_INIT_QUARANTINED);
 run_session(SESSION_STOP_FAILED,IWL_INIT_QUARANTINED);
 run_session(SESSION_RELEASE_FAILED,IWL_INIT_QUARANTINED);
 run_session(SESSION_CAL_OK,IWL_INIT_CALIBRATED);
 run_session(SESSION_CAL_COMPLETE_BEFORE_ACK,IWL_INIT_CALIBRATED);
 run_session(SESSION_CAL_BAD_ACK,IWL_INIT_QUARANTINED);
 run_session(SESSION_CAL_MISSING_RECORD,IWL_INIT_QUARANTINED);
 run_session(SESSION_CAL_TIMEOUT,IWL_INIT_CAL_TIMEOUT);
 run_session(SESSION_CAL_STOP_FAILED,IWL_INIT_QUARANTINED);
 puts("PASS: two guarded INIT calibration commands, 20 notices, async refill, both completion orders and four failure paths");
 puts("PASS: authentic INIT upload to validated board data on one owned queue; 13 fault paths and complete teardown");
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*input=fopen(argv[1],"rb");
  assert(input&&fread(firmware,1,sizeof firmware,input)==sizeof firmware&&fgetc(input)==EOF);
  fclose(input);assert(iwl8265_read_profile(firmware,sizeof firmware,&profile));
 }
 fixture();
 assert(bus.io.hold(bus.io.ctx,EPOCH));
 uint32_t ignored=0;
 assert(!bus.io.write(bus.io.ctx,IWL_CMD_MMIO,0x460,0x101));
 assert(!bus.io.write(bus.io.ctx,IWL_CMD_MMIO,0x1d00,0x80000008u));
 assert(!bus.io.write(bus.io.ctx,IWL_CMD_PRPH,0xa02c10,0xff));
 assert(!bus.io.write(bus.io.ctx,IWL_CMD_SRAM,SCD+0x608,0));
 assert(!bus.io.read(bus.io.ctx,IWL_CMD_MMIO,0x450,&ignored));
 assert(bus.io.release(bus.io.ctx)&&!f.writes&&!f.wprph&&!f.wsram);
 assert(!iwl8265_cmd_hw_open(&q,&bus.io,&r,EPOCH,bc,sizeof bc,TX_BUS)&&!f.writes);
 assert(open_hw()&&q.phase==IWL_CMD_HW_ACTIVE&&!f.held&&!f.kicks&&f.mmio[0x19d0/4]==TX_BUS>>8);
 for(unsigned i=0;i<sizeof bc;i++)assert(!bc[i]);
 assert(f.prph[2]==BC_BUS>>10&&f.sram[0x604/4]==0x00400040);
 const unsigned bytes[]={2048,0,104,0,22,0,32};
 for(unsigned i=0;i<7;i++){
  assert(iwl8265_cmd_hw_issue(&q)&&!iwl8265_cmd_hw_issue(&q)&&f.kicks==i+1);
  assert(iwl8265_cmd_hw_poll(&q)==IWL_NVM_IGNORE);
  reply(bytes[i],!bytes[i]);
  assert(iwl8265_cmd_hw_poll(&q)==(i==6?IWL_NVM_COMPLETE:IWL_NVM_ACCEPTED));
 }
 assert(c.nvm.used==2206&&f.rx_post_changes==1&&f.to_cpu==14);
 assert(iwl8265_cmd_hw_close(&q)&&q.phase==IWL_CMD_HW_QUIET&&!f.contained&&f.stop_waits==2);
 assert(!f.held&&!f.mmio[TX7/4]&&f.good);

 fixture();f.prph[0]^=4;assert(!open_hw()&&f.contained==1&&!f.writes);
 fixture();f.mmio[0x1d00/4]=0x80000008u;assert(!open_hw()&&!f.writes&&f.contained);
 fixture();assert(open_hw());f.prph[0x254/4]|=2;
 assert(!iwl8265_cmd_hw_issue(&q)&&!f.kicks&&f.contained&&c.state==IWL_CMD_FAILED);
 fixture();assert(open_hw());f.uncertain=1;
 assert(!iwl8265_cmd_hw_issue(&q)&&f.kicks==1&&f.contained&&!iwl8265_cmd_hw_issue(&q)&&f.kicks==1);
 fixture();assert(open_hw());f.route_loss=1;
 assert(!iwl8265_cmd_hw_issue(&q)&&f.kicks==1&&f.contained);
 fixture();assert(open_hw()&&iwl8265_cmd_hw_issue(&q));w16(rx+IWL_RX_STATUS,r.posted+1);
 assert(iwl8265_cmd_hw_poll(&q)==IWL_NVM_ERROR&&!r.valid&&f.contained);
 fixture();assert(open_hw());f.stuck=f.abort_fails=1;
 assert(!iwl8265_cmd_hw_close(&q)&&q.phase==IWL_CMD_HW_FAILED&&q.contained==2&&f.contained==1&&f.stop_waits==100);
 if(argc==2)sessions();
 puts("PASS: modeled command scheduler, seven NVM reads, receive publication, uncertain doorbell and guarded TX stop");
}
