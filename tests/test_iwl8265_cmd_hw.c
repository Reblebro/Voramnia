#include "iwl8265_cmd_bus.h"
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
 unsigned stop_waits,rx_post_changes;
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
   assert(v==f.kicks+1&&wire[0]==0x88&&!wire[4]&&!wire[5]&&le16(wire+2)==v-1);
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
 case 0x450:return read(ctx,IWL_CMD_PRPH,f.rprph,v);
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
 puts("PASS: modeled command scheduler, seven NVM reads, receive publication, uncertain doorbell and guarded TX stop");
}
