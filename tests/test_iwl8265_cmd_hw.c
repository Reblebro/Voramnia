#include "iwl8265_runtime_session.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SCD 0x804000u
#define TX_BUS 0xe20000000ull
#define RX_BUS 0xe30000000ull
#define BC_BUS 0xe40000000ull
enum { SCD_REG=0xa02c00, EPOCH=819, TX_KICK=0x460, TX7=0x1de0, RX_POST=0x1bc8 };
static _Alignas(4096) uint8_t rx[IWL_INIT_RX_BYTES],tx[IWL_CMD_ARENA_BYTES],bc[IWL_CMD_BC_BYTES];
static _Alignas(4096) uint8_t rt_rx[IWL_INIT_RX_BYTES],rt_tx[IWL_CMD_RT_BYTES],rt_bc[IWL_CMD_BC_BYTES];
static _Alignas(32768) uint8_t rt_page[IWL_PG_WINDOWS][IWL_PG_BLOCK];
#define PAGE_BUS UINT64_C(0xe60000000)
static uint8_t nvm[IWL_NVM_LIMIT],firmware[2432528];
static struct iwl8265_fw_profile profile={.dqa=1,.nvm_version=3};
static struct iwl8265_init_rx r;
static struct iwl8265_command c;
static struct iwl8265_cmd_hw q;
static struct iwl8265_cmd_bus bus;
static struct fake {
 uint32_t mmio[8192/4],prph[0x400/4],sram[IWL_CMD_SCD_END/4];
 unsigned held,good,contained,writes,kicks,sent,flush,to_cpu,stuck,uncertain,route_loss,abort_fails;
 unsigned stop_waits,rx_post_changes,read_scd_count,fail_scd,allow_cal,runtime;
 uint32_t rprph,wprph,rsram,wsram;
} f;
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|(uint32_t)le16(p+2)<<16;}
static void w16(uint8_t*p,unsigned w){p[0]=(uint8_t)w;p[1]=(uint8_t)(w>>8);}
static void w32(uint8_t*p,uint32_t w){w16(p,w);w16(p+2,w>>16);}
static int guard(void*ctx,uint64_t epoch){assert(ctx==&f);return f.good&&epoch==(unsigned)(EPOCH+f.runtime);}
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
   const uint8_t*wire=f.runtime?rt_tx+IWL_CMD_RING_BYTES+(size_t)(v-1)*IWL_CMD_RT_STRIDE:
    tx+IWL_CMD_RING_BYTES+(size_t)(v-1)*IWL_CMD_STRIDE;
   assert(v==f.kicks+1&&le16(wire+2)==v-1);
   if(f.runtime){
    const uint8_t*tfd=rt_tx+(size_t)(v-1)*IWL_CMD_TFD_BYTES;
    const unsigned bytes=le16(tfd+8)>>4;
    if(v==1){
     assert(wire[0]==0x4f&&wire[1]==1&&bytes==152&&le16(wire+4)==144&&!le16(wire+6));
     assert(le32(wire+8)==0x307&&le32(wire+12)==15&&le32(wire+16)==5);
     for(unsigned i=0;i<IWL_PG_WINDOWS;i++)assert(le32(wire+20+4*i)==(PAGE_BUS+i*IWL_PG_BLOCK)>>12);
    }else if(v==2)assert(wire[0]==0x98&&!wire[1]&&bytes==8);
    else if(v<=22)assert(wire[0]==0x6c&&!wire[1]&&bytes==8+le16(wire+6));
    else if(v==23)assert(wire[0]==0x6a&&!wire[1]&&bytes==16&&le32(wire+8)==profile.runtime_cal.flow&&le32(wire+12)==profile.runtime_cal.event);
    else if(v==24)assert(wire[0]==0&&wire[1]==5&&bytes==12&&le32(wire+8)==0);
    else if(v==25)assert(wire[0]==0xc8&&!wire[1]&&bytes==32&&le32(wire+4)==0x105a5a);
    else if(v==26)assert(wire[0]==0x18&&!wire[1]&&bytes==52&&le16(wire+6)==0xffff&&!le32(wire+44));
    else if(v==27)assert(wire[0]==8&&!wire[1]&&bytes==40&&wire[20]==1&&wire[21]==1);
    else if(v==28)assert(wire[0]==0x0c&&wire[1]==1&&bytes==104&&wire[52]==1&&!wire[51]);
    else{
     assert(v==29&&wire[0]==0x0d&&wire[1]==1&&bytes==1692&&le16(wire+4)==1684);
     const uint8_t*p=wire+8;
     assert(le32(p+4)==0x100&&(le16(p+12)&8u)&&p[45]==1&&p[52]==1);
     for(unsigned j=56;j<1684;j++)if(j!=48+52*8+2)assert(p[j]==0);
    }
   }else if(!f.allow_cal||v<=7)assert(wire[0]==0x88&&!wire[4]&&!wire[5]);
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
 assert(ctx==&f&&epoch==(unsigned)(EPOCH+f.runtime)&&!f.contained);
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
  assert(session.calibration.phase==IWL_CAL_SEALED&&session.calibration.epoch==(unsigned)(EPOCH+f.runtime)&&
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
/* Boot real regular firmware bytes after the exact INIT fixture and run
   every command through the same register/descriptor model. */
enum { RT_OK, RT_BAD_EPOCH, RT_WRONG_ADAPTER, RT_COLLISION, RT_PAGE_TAMPER,
       RT_RUNTIME_NO_ALIVE, RT_NO_PAGING_ACK, RT_MISMATCHED_ACK, RT_AMBIGUOUS_STOP,
       RT_SURVEY_OK, RT_SURVEY_EARLY, RT_SURVEY_NO_CHANNEL, RT_SURVEY_NO_AUX,
       RT_SURVEY_NO_COMPLETE, RT_SURVEY_BAD_FRAME, RT_SURVEY_STOP_FAILED };
static struct {
 unsigned mode,prepared,exposed,stopped,released,cpu,sections,chunk,wait_us,tick,closed,answered;
} rt;
static struct iwl8265_runtime_session runtime_session;
static int rt_prepare(void*ctx,struct iwl8265_runtime_windows*w){
 assert(ctx==&f&&!rt.prepared++&&!f.writes);
 w->cmd=(struct iwl8265_init_windows){
  {rt_rx,RX_BUS,sizeof rt_rx},{staging,STAGE_BUS,sizeof staging},
  {rt_tx,TX_BUS,sizeof rt_tx},{rt_bc,BC_BUS,sizeof rt_bc}
 };
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++)
  w->paging[i]=(struct iwl_pg_dma){rt_page[i],PAGE_BUS+i*IWL_PG_BLOCK,i?IWL_PG_BLOCK:IWL_PG_PAGE};
 if(rt.mode==RT_COLLISION)w->paging[1].bus=BC_BUS;
 return 1;
}
static int rt_expose(void*ctx){
 assert(ctx==&f&&rt.prepared&&!rt.exposed++);return 1;
}
static int rt_release(void*ctx,int quiet){
 assert(ctx==&f&&quiet&&!rt.released++&&!f.contained);
 assert(!rt.exposed||rt.stopped);
 rt.exposed=0;return 1;
}
static int rt_preflight(void*ctx){assert(ctx==&f&&!rt.prepared);return 1;}
static int rt_start(void*ctx,const struct iwl8265_rx_layout*r){
 assert(ctx==&f&&rt.exposed&&r->descriptor_reg==RX_BUS>>8&&r->posted==8);
 if(rt.mode==RT_PAGE_TAMPER)rt_page[1][10]^=1;
 f.mmio[RX_POST/4]=r->posted;rt.cpu=1;return 1;
}
static int rt_transfer(void*ctx,const struct iwl8265_chunk*c,
 const struct iwl8265_fh_write*w,uint32_t*ack){
 assert(ctx==&f&&c->ticket==++rt.chunk&&c->cpu==rt.cpu&&w[2].value==(uint32_t)STAGE_BUS);
 assert(!memcmp(firmware+c->source,staging,c->length));
 *ack=c->ticket;return 1;
}
static int rt_section(void*ctx,unsigned cpu,unsigned count){
 assert(ctx==&f&&cpu==rt.cpu&&count==++rt.sections&&count<=4);return 1;
}
static int rt_finish_cpu(void*ctx,unsigned cpu){
 assert(ctx==&f&&cpu==rt.cpu++&&rt.sections==4);
 rt.sections=0;return 1;
}
static int rt_wait_begin(void*ctx,unsigned us){
 assert(ctx==&f&&!f.held&&rt.cpu==3);
 assert(!rt.wait_us?us==IWL_FW_ALIVE_US:(us==IWL_INIT_REPLY_US||us==IWL_RT_SURVEY_US));
 rt.wait_us=us;rt.tick=0;return 1;
}
static enum iwl_wait_state rt_wait_poll(void*ctx,int force){
 assert(ctx==&f&&force&&!f.held);
 return rt.tick*IWL_FW_ALIVE_STEP>=rt.wait_us?IWL_WAIT_TIMEOUT:IWL_WAIT_READY;
}
static uint8_t *rt_fresh(void){
 assert(rt.closed<f.mmio[RX_POST/4]);
 return rt_rx+(size_t)(++rt.closed)*4096;
}
static void rt_rx_closed(void){w16(rt_rx+IWL_RX_STATUS,rt.closed);}
static void mock_beacon(uint8_t*p){
 w32(p,72);p[4]=0xc0;p[7]=0x80;w16(p+28,1);w16(p+30,1);
 uint8_t*q=p+128;
 w32(q,12+45);q[4]=0xc1;q[7]=0x80;w16(q+8,45);
 uint8_t*b=q+12;
 b[0]=0x80;b[16]=2;b[21]=1;w16(b+34,17);
 b[37]=4;memcpy(b+38,"Lab\x01",4);
 b[42]=3;b[43]=1;b[44]=1;
 w32(q+57,3);w32(p+192,0x55550000u);
}
static void mock_complete(uint8_t*p,unsigned uid){
 w32(p,20);p[4]=0x0f;p[5]=1;p[7]=0x80;
 w32(p+8,uid);p[14]=1;w32(p+64,0x55550000u);
}
static int rt_survey_rx(void){
 if(f.kicks==29){
  const int early=rt.mode==RT_SURVEY_EARLY;
  if(rt.tick==2&&!early){
   uint8_t*p=rt_fresh();cal_ack(p,0x0d,28);p[5]=1;
   assert(++rt.answered==29);f.prph[0x68/4]=29;rt_rx_closed();
  }
  if(rt.tick==3){
   uint8_t*p=rt_fresh();mock_beacon(p);
   if(rt.mode==RT_SURVEY_BAD_FRAME)w32(p+192,0x003f0008);
   rt_rx_closed();
  }
  if(rt.tick==4){mock_complete(rt_fresh(),0x200);rt_rx_closed();} /* stale UID */
  if(rt.tick==5&&rt.mode!=RT_SURVEY_NO_COMPLETE){mock_complete(rt_fresh(),0x100);rt_rx_closed();}
  if(rt.tick==6&&early){
   uint8_t*p=rt_fresh();cal_ack(p,0x0d,28);p[5]=1;
   assert(++rt.answered==29);f.prph[0x68/4]=29;rt_rx_closed();
  }
  return 1;
 }
 if(rt.tick==2&&f.kicks>rt.answered){
  const uint8_t*wire=rt_tx+IWL_CMD_RING_BYTES+(size_t)(f.kicks-1)*IWL_CMD_RT_STRIDE;
  assert(f.kicks==++rt.answered);
  uint8_t*p=rt_fresh();cal_ack(p,wire[0],f.kicks-1);p[5]=wire[1];
  if(f.kicks==25){
   w32(p,224);memset(p+8,0,220);p[12]='S';p[13]='U';w32(p+20,51);
   w32(p+24+(rt.mode==RT_SURVEY_NO_CHANNEL?5u:0u)*4,0x101);
   w32(p+24+14*4,0x101);
   w32(p+256,0x55550000u);
  }
  if(f.kicks==26){w32(p,8);w32(p+8,rt.mode==RT_SURVEY_NO_AUX?2:1);}
  f.prph[0x68/4]=f.kicks;rt_rx_closed();
 }
 return 1;
}
static int rt_sync(void*ctx,unsigned usec){
 assert(ctx==&f&&usec==IWL_FW_ALIVE_STEP&&!f.held);
 rt.tick++;
 if(f.kicks>23)return rt_survey_rx();
 if(rt.tick!=2)return 1;
 if(!rt.closed){
  if(rt.mode==RT_RUNTIME_NO_ALIVE)return 1;
  uint8_t*p=rt_rx+4096;
  p[0]=112;p[4]=1;p[7]=0x80;w16(p+8,0xcafe);w32(p+48,SCD);w32(p+128,0x55550000);
 }else if(f.kicks>rt.answered){
  if(rt.mode==RT_NO_PAGING_ACK&&f.kicks==1)return 1;
  const uint8_t*wire=rt_tx+IWL_CMD_RING_BYTES+(size_t)(f.kicks-1)*IWL_CMD_RT_STRIDE;
  assert(f.kicks==++rt.answered);
  uint8_t*p=rt_rx+(size_t)(rt.closed+1)*4096;
  cal_ack(p,wire[0],f.kicks-1);
  p[5]=(rt.mode==RT_MISMATCHED_ACK&&f.kicks==1)?0:wire[1];
  f.prph[0x68/4]=f.kicks;
 }else return 1;
 assert(++rt.closed<=f.mmio[RX_POST/4]);
 w16(rt_rx+IWL_RX_STATUS,rt.closed);
 return 1;
}
static int rt_stop(void*ctx){
 assert(ctx==&f&&!rt.stopped++&&rt.exposed&&!f.held&&!f.mmio[TX7/4]);
 return rt.mode!=RT_AMBIGUOUS_STOP&&rt.mode!=RT_SURVEY_STOP_FAILED;
}
static void runtime_case(unsigned mode,enum iwl_runtime_result want){
 run_session(SESSION_CAL_OK,IWL_INIT_CALIBRATED);
 assert(session.runtime_ready&&session.calibration.epoch==EPOCH);
 memset(&f,0,sizeof f);f.good=1;f.runtime=1;f.prph[0]=SCD;
 memset(&rt,0,sizeof rt);rt.mode=mode;
 memset(&runtime_session,0,sizeof runtime_session);
 const struct iwl8265_boot_ops boot={
  .ctx=&f,.preflight=rt_preflight,.start_rx=rt_start,.transfer=rt_transfer,.section=rt_section,
  .cpu_done=rt_finish_cpu,.sync_rx=rt_sync,.stop=rt_stop,.wait={rt_wait_begin,rt_wait_poll}
 };
 const struct iwl8265_runtime_memory mem={&f,rt_prepare,rt_expose,rt_release};
 const struct iwl8265_init_ops own={.boot=&boot,.bar=&bar,.sram_start=SCD-0x1000,.sram_end=SCD+0x1000,
  .epoch=mode==RT_BAD_EPOCH?EPOCH:EPOCH+1,.cal_adapter=mode==RT_WRONG_ADAPTER?0x095b:0x095a,
  .scan_policy=mode>=RT_SURVEY_OK?IWL_SURVEY_BOOT_POLICY:0};
 const enum iwl_runtime_result seen=iwl8265_runtime_run(&runtime_session,&session,&mem,&own,firmware,sizeof firmware);
 assert(seen==want);
 if(want==IWL_RT_REJECTED){assert(!rt.prepared&&!rt.exposed&&!f.writes&&session.runtime_ready);return;}
 if(want==IWL_RT_REPLAYED)assert(rt.chunk==10&&f.kicks==23&&rt.answered==23&&rt.released);
 if(mode==RT_COLLISION)assert(!rt.exposed&&!rt.chunk&&!f.writes&&rt.released);
 if(mode==RT_PAGE_TAMPER)assert(!f.kicks&&f.contained);
 if(mode==RT_NO_PAGING_ACK)assert(f.kicks==1&&!rt.answered&&rt.stopped&&rt.released);
 if(mode==RT_MISMATCHED_ACK)assert(f.kicks==1&&rt.answered==1&&f.contained&&!rt.released);
 if(mode==RT_AMBIGUOUS_STOP)assert(f.kicks==23&&rt.stopped&&!rt.released);
 if(want==IWL_RT_SURVEY_READY){
  assert(rt.stopped&&rt.released&&f.kicks==29&&rt.answered==29);
  assert(runtime_session.view.count==1&&!strcmp(runtime_session.view.name[0],"Lab?"));
 }else assert(!runtime_session.view.count);
 if(mode==RT_SURVEY_NO_CHANNEL)assert(f.kicks==25&&rt.stopped&&rt.released);
 if(mode==RT_SURVEY_NO_AUX)assert(f.kicks==26&&rt.stopped&&rt.released);
 if(mode==RT_SURVEY_NO_COMPLETE)assert(f.kicks==29&&rt.stopped&&rt.released);
 if(mode==RT_SURVEY_BAD_FRAME)assert(f.contained&&!rt.released);
 if(mode==RT_SURVEY_STOP_FAILED)assert(rt.stopped&&!rt.released);
 assert(!session.runtime_ready&&session.calibration.phase==IWL_CAL_FAILED&&
        runtime_session.pager.phase==IWL_PG_FAILED);
 assert(iwl8265_runtime_run(&runtime_session,&session,&mem,&own,firmware,sizeof firmware)==IWL_RT_REJECTED);
}
static void runtime_cases(void){
 runtime_case(RT_OK,IWL_RT_REPLAYED);
 runtime_case(RT_BAD_EPOCH,IWL_RT_REJECTED);
 runtime_case(RT_WRONG_ADAPTER,IWL_RT_REJECTED);
 runtime_case(RT_COLLISION,IWL_RT_NO_DMA);
 runtime_case(RT_PAGE_TAMPER,IWL_RT_QUARANTINE);
 runtime_case(RT_RUNTIME_NO_ALIVE,IWL_RT_ALIVE);
 runtime_case(RT_NO_PAGING_ACK,IWL_RT_DEADLINE);
 runtime_case(RT_MISMATCHED_ACK,IWL_RT_QUARANTINE);
 runtime_case(RT_AMBIGUOUS_STOP,IWL_RT_QUARANTINE);
 runtime_case(RT_SURVEY_OK,IWL_RT_SURVEY_READY);
 runtime_case(RT_SURVEY_EARLY,IWL_RT_SURVEY_READY);
 runtime_case(RT_SURVEY_NO_CHANNEL,IWL_RT_SURVEY_FAILED);
 runtime_case(RT_SURVEY_NO_AUX,IWL_RT_SURVEY_FAILED);
 runtime_case(RT_SURVEY_NO_COMPLETE,IWL_RT_SURVEY_TIMEOUT);
 runtime_case(RT_SURVEY_BAD_FRAME,IWL_RT_QUARANTINE);
 runtime_case(RT_SURVEY_STOP_FAILED,IWL_RT_QUARANTINE);
 puts("PASS: pinned firmware to one passive scan and a local network name; stale completions, policy, timeout and quarantine");
 puts("PASS: distinct regular firmware boot, exact wide paging ACK, 20 calibration replays and eight failed transitions");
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
 if(argc==2){sessions();runtime_cases();}
 puts("PASS: modeled command scheduler, seven NVM reads, receive publication, uncertain doorbell and guarded TX stop");
}
