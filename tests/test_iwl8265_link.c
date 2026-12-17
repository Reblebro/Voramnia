#include "iwl8265_link.h"
#include "iwl8265_native_dma.h"
#include "iwl8265_fw_profile.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(4096) unsigned char dma[IWL_NATIVE_DMA_BYTES];
enum { WARM_BUS=0x18000000+IWL_NATIVE_WARM_OFFSET, WARM_PTR=WARM_BUS>>4, OLD_WARM=0x1f00000 };
static unsigned char firmware[2432528];
static uint32_t radio_sku=0x00330018;
static struct mock {
 uint32_t csr[8192/4],bank,prph_rd,prph_wr,scd;
 uint16_t cmd;
 unsigned calls,plugs,armed,transfers,stops,issued,stage_ok,buf_live;
 unsigned wait_begin_us,wait_at,held,cpu_reset,ready_writes,waited,bme_writes,contained;
 unsigned deny,dmar_changed,queues_busy,unclear,no_reply,stale,broken,rf,cap_changed,stuck_mail;
 unsigned scd_writes,scd_stuck,scd_reactivates;
 unsigned warm_writes,warm_fail,warm_changed,bar_stores,device_gone,phase_fault,contained_now;
 struct iwl8265_link link;
 struct iwl8265_fh fh;
} m;

static int command(void*c,uint16_t*cmd){assert(c==&m);if(m.cap_changed)return 0;*cmd=m.cmd;return 1;}
static int change(void*c,uint16_t old,uint16_t word){
 assert(c==&m&&m.cmd==old&&((old^word)&~0x406u)==0);
 if(word&4){
  assert(m.buf_live&&m.stage_ok&&word==0x406&&m.csr[0x197c/4]==WARM_PTR&&m.warm_writes==1&&!m.scd);
  if(m.scd_reactivates)m.scd=1;
  for(unsigned i=IWL_NATIVE_WARM_OFFSET;i<sizeof dma;i++)assert(dma[i]==0);
  m.bme_writes++;
 }
 m.cmd=word;return 1;
}
static int contain(void*c,uint16_t old,uint16_t off){
 assert(c==&m&&(old^off)==4&&old==0x406&&off==0x402);
 if(m.device_gone||(m.cmd!=off&&m.cmd!=old))return 0;
 m.cmd=off;m.contained++;return 1;
}
static int allow(void*c){
 assert(c==&m&&m.cmd==0x402&&m.buf_live&&!m.held);
 return !m.dmar_changed;
}
static int read(void*c,uint32_t a,uint32_t*v){
 assert(c==&m&&iwl8265_init_register(a,0)&&(m.cmd&0x402)==0x402);
 if(a>=0x400)assert(m.held);
 if(a==0x450){
  assert(m.prph_rd==0x03001ff8||m.prph_rd==0x03002c10);
  *v=m.prph_rd==0x03002c10?m.scd:m.bank;return 1;
 }
 *v=m.csr[a/4];return 1;
}
static int write(void*c,uint32_t a,uint32_t v){
 assert(c==&m&&iwl8265_init_register(a,1)&&(m.cmd&0x402)==0x402&&!m.link.stopped);
 m.bar_stores++;
 if(a>=0x400)assert(m.held);
 if(a==0x24){m.held=(v&8)!=0;}
 if(a==0){
  assert(!(v&((1u<<27)|(1u<<25)))&&!m.deny);
  m.ready_writes++;
 }
 if(a==0x20&&v==0x80){
  assert(!(m.cmd&4));
  m.cpu_reset++;m.csr[0]=0;m.csr[0x1c44/4]=1u<<24;
  m.csr[0x24/4]=1|(m.rf?0:1u<<27);
 }
 if(a==0x20&&(v&0x200)){m.stops++;if(!m.unclear)v|=0x100;}
 if(a==8||a==16){if(!m.stale)m.csr[a/4]&=~v;return 1;}
 if(a==0x197c){
  assert(!(m.cmd&4)&&(v==WARM_PTR||v==OLD_WARM));
  m.warm_writes++;
  m.csr[a/4]=v;
  return !m.warm_fail||v==OLD_WARM;
 }
 if(a==0x5c){
  assert(!(m.cmd&4)&&v==6);
  if(!m.stuck_mail)m.csr[0x54/4]&=~v;
  return 1;
 }
 if(a==0x444){assert(v==0x0300300c||v==0x03001ff8||v==0x03002c10);m.prph_wr=v;}
 if(a==0x448)m.prph_rd=v;
 if(a==0x44c){
  if(m.prph_wr==0x0300300c){assert(v==1u<<24);m.issued++;}
  else if(m.prph_wr==0x03002c10){
   assert(!(m.cmd&4)&&!v&&!m.warm_writes);m.scd_writes++;
   if(!m.scd_stuck)m.scd=v;
  }else{assert(m.prph_wr==0x03001ff8);m.bank=v;}
 }
 if(a==0x1bc4||a==0x1bc0)assert(!(m.cmd&4)&&!m.csr[0x1c00/4]);
 if(a==0x1c00){
  if(v)assert((m.cmd&4)&&m.buf_live&&m.csr[0x197c/4]==WARM_PTR);
  else assert(m.held&&m.buf_live); /* Stop before bus mastering. */
  m.csr[0x1c44/4]=v?0:1u<<24;
 }
 if(a==0x1e20&&v){
  assert(m.issued&&m.stage_ok&&m.csr[0xc/4]==(1u<<27));
  assert(m.csr[0x1948/4]==0x18009000&&m.csr[0x194c/4]&&
         (m.csr[0]&0xff0f)==0x9005&&!(m.csr[0x54/4]&6));
  if(!m.transfers){
   /* Actual pinned INIT TLV #1: the 712-byte CPU1 header in shared SRAM. */
   assert(m.csr[0x19c8/4]==0x00404000&&m.csr[0x194c/4]==0x2c8);
   assert(m.csr[0x1e28/4]==0x00101003&&v==0x80100000);
   assert(!memcmp(dma+IWL_RX_BYTES,firmware+0xc2b04,0x2c8));
  }
  m.transfers++;

 }
 m.csr[a/4]=v;
 return 1;
}
static int delay(void*c,unsigned us){
 assert(c==&m&&us&&us<=5500);
 m.waited+=us;
 /* No raw FH bit on this model. The summary only appears once the lease
    is released and the service channel has been started. */
 if(us==50&&!m.held&&!m.broken&&m.transfers&&m.csr[0x1e20/4]&&!(m.csr[8/4]&(1u<<27)))
  m.csr[8/4]|=1u<<27;
 return 1;
}
static int publish(void*c){assert(c==&m&&m.held&&m.buf_live&&(m.cmd&4));m.plugs++;return 1;}
static int enter(void*c){assert(c==&m);return iwl8265_link_enter(&m.link);}
static int leave(void*c){assert(c==&m);return iwl8265_link_leave(&m.link);}
static int pr(void*c,uint32_t a,uint32_t*v){assert(c==&m);return iwl8265_link_prph_read(&m.link,a,v);}
static int pw(void*c,uint32_t a,uint32_t v){assert(c==&m);return iwl8265_link_prph_write(&m.link,a,v);}
static int bus_off(void*c){assert(c==&m);return iwl8265_link_bus_off(&m.link);}
static int release_link(void*c){
 assert(c==&m&&!(m.cmd&4));
 if(m.warm_changed)m.csr[0x197c/4]=0x1f80000;
 return iwl8265_link_release(&m.link);
}
static const struct iwl8265_link_io link={
 {&m,8192,read,write,delay,publish},command,change,allow,contain
};
static int wait_begin(void*c,unsigned us){
 assert(c==&m&&(us==IWL_FW_CHUNK_US||us==IWL_FW_ALIVE_US));
 m.wait_begin_us=us;m.wait_at=m.waited;return 1;
}
static enum iwl_wait_state wait_poll(void*c,int force){
 (void)force;assert(c==&m&&!m.held);
 return m.waited-m.wait_at<m.wait_begin_us?IWL_WAIT_READY:IWL_WAIT_TIMEOUT;
}
static const struct iwl8265_fh_io fh={
 {&m,8192,read,write,delay,publish},enter,leave,pr,pw,bus_off,release_link,{wait_begin,wait_poll}
};
static int reserve(void*c,struct iwl_boot_buffers*out){
 assert(c==&m&&!m.cmd&&!m.buf_live);
 memset(dma,0,sizeof dma);
 *out=(struct iwl_boot_buffers){{dma,0x18000000,IWL_RX_BYTES},
                               {dma+IWL_RX_BYTES,0x18009000,IWL8265_CHUNK_MAX}};
 return 1;
}
static int expose(void*c){assert(c==&m&&!m.cmd&&!m.buf_live);m.buf_live=1;return 1;}
static int free_buffers(void*c,int quiet){
 assert(c==&m&&quiet&&!m.cmd&&m.buf_live);m.buf_live=0;return 1;
}
static int preflight(void*c){assert(c==&m);m.calls++;return 1;}
static int rx_clock(void*c){
 assert(c==&m&&m.held&&m.cmd==0x406&&m.csr[0x1c00/4]==0x80801114&&!m.csr[0x1bc8/4]);
 return 1;
}
static int start(void*c,const struct iwl8265_rx_layout*r){
 assert(c==&m);
 if(!iwl8265_link_prepare(&m.link,&link,radio_sku))return 0;
 if(m.queues_busy)m.csr[0x1d00/4]=1u<<31;
 if(m.stale){m.csr[2]=1u<<27;m.csr[4]=1;}
 m.stage_ok=1;
 if(!iwl8265_fh_prime_receive(&m.fh,r))return 0;
 assert(m.csr[0x1bc4/4]==r->descriptor_reg&&m.csr[0x1bc0/4]==r->status_reg&&
        !m.csr[0x1c00/4]&&!(m.cmd&4)&&!m.plugs);
 m.link.stage=IWL_LINK_RX_POINTERS;
 if(!iwl8265_link_arm(&m.link,WARM_BUS))return 0;
 if(m.phase_fault==1)goto emergency;
 if(!iwl8265_fh_activate_receive(&m.fh,r,rx_clock))return 0;
 if(m.phase_fault==2||m.phase_fault==3)goto emergency;
 return iwl8265_fh_release_cpu(&m.fh);
emergency:
 {
  const unsigned stores=m.bar_stores;
  m.device_gone=m.phase_fault==3;
  m.contained_now=iwl8265_link_emergency(&m.link)?1u:2u;
  assert(m.bar_stores==stores&&m.link.stopped);
  return 0;
 }
}
static int transfer(void*c,const struct iwl8265_chunk*x,const struct iwl8265_fh_write*w,uint32_t*a){
 assert(c==&m);return iwl8265_fh_transfer(&m.fh,x,w,a);
}
static int section(void*c,unsigned cpu,unsigned n){assert(c==&m);return iwl8265_fh_section(&m.fh,cpu,n);}
static int done(void*c,unsigned cpu){assert(c==&m);return iwl8265_fh_cpu_done(&m.fh,cpu);}
static int sync_rx(void*c,unsigned us){
 assert(c==&m&&us==1000&&m.transfers==11&&m.cmd==0x406&&m.csr[0x1af0/4]==UINT32_MAX);
 m.waited+=us;
 if(!m.no_reply){
  dma[IWL_RX_STATUS]=1;
  unsigned char*p=dma+IWL_RX_PAGE;
  p[0]=68;p[4]=1;p[7]=0x80;p[8]=0xfe;p[9]=0xca;
 }
 return 1;
}
static int stop(void*c){
 assert(c==&m);
 if(m.contained_now)return 0;
 if(m.link.armed)return iwl8265_fh_stop(&m.fh);
 return bus_off(c)&&release_link(c);
}
static const struct iwl_boot_memory ram={&m,reserve,expose,free_buffers};
static const struct iwl8265_boot_ops ops={&m,preflight,start,transfer,section,done,sync_rx,stop,{wait_begin,wait_poll}};
static void reset(void){
 memset(&m,0,sizeof m);
 m.csr[0x24/4]=1|(1u<<27);m.csr[0x28/4]=0x235;
 m.csr[0x54/4]=0x16;m.csr[0x197c/4]=OLD_WARM;
 m.fh=(struct iwl8265_fh){.io=&fh,.staging_bus=0x18009000};
}
static enum iwl8265_boot_result boot(void){return iwl8265_boot_run(&ram,&ops,firmware,sizeof firmware);}
int main(int argc,char**argv){
 assert(!iwl8265_init_register(0x1d00,1)&&!iwl8265_init_register(0x800,1));
 reset();assert(iwl8265_link_prepare(&m.link,&link,radio_sku));
 assert(m.cpu_reset==1&&m.cmd==0x402&&m.ready_writes==4); /* Ready twice, HAP, SKU. */
 assert((m.csr[0]&(0xff0f|(1u<<19)|(1u<<22)))==(0x9005|(1u<<19)|(1u<<22))&&m.csr[0x54/4]==0x10);
 assert(!iwl8265_init_register(0x1eb8,1)&&iwl8265_init_register(0x1eb8,0));
 reset();m.stuck_mail=1;assert(!iwl8265_link_prepare(&m.link,&link,radio_sku)&&!m.bme_writes&&
                               m.link.stage==IWL_LINK_MAILBOX);
 assert(iwl8265_link_release(&m.link)&&!(m.csr[0]&0xff0f)&&!m.cmd);
 reset();assert(iwl8265_link_prepare(&m.link,&link,radio_sku));
 m.buf_live=m.stage_ok=1;m.scd=0xff;
 assert(!iwl8265_link_arm(&m.link,WARM_BUS+4)&&!m.warm_writes&&!m.bme_writes);
 assert(!iwl8265_link_arm(&m.link,1ULL<<32)&&!m.warm_writes&&!m.bme_writes);
 assert(iwl8265_link_arm(&m.link,WARM_BUS)&&m.cmd==0x406&&!m.scd&&m.scd_writes==1);
 assert(iwl8265_link_enter(&m.link));
 assert(!iwl8265_link_prph_write(&m.link,IWL8265_SCD_TXFACT,0)&&iwl8265_link_leave(&m.link));
 m.cap_changed=1;
 assert(!iwl8265_link_bus_off(&m.link)&&m.contained==1&&m.cmd==0x402);
 reset();m.deny=1;m.csr[0]=1u<<25;
 assert(!iwl8265_link_prepare(&m.link,&link,radio_sku)&&m.link.stage==IWL_LINK_OWNER);
 assert(!m.cpu_reset&&!m.ready_writes&&iwl8265_link_release(&m.link)&&!m.cmd);
 reset();m.csr[0x28/4]=0x220;
 assert(!iwl8265_link_prepare(&m.link,&link,radio_sku)&&m.link.stage==IWL_LINK_CSR);
 assert(!m.cpu_reset&&!m.ready_writes&&iwl8265_link_release(&m.link)&&!m.cmd);
 reset();m.csr[0x24/4]|=8;
 assert(!iwl8265_link_prepare(&m.link,&link,radio_sku)&&!m.ready_writes&&iwl8265_link_release(&m.link));
 for(unsigned bad=0;bad<2;bad++){
  reset();assert(iwl8265_link_prepare(&m.link,&link,radio_sku));
  m.buf_live=m.stage_ok=1;m.scd=bad?UINT32_MAX:0xff;m.scd_stuck=!bad;
  assert(!iwl8265_link_arm(&m.link,WARM_BUS)&&m.link.stage==IWL_LINK_SCHEDULER&&
         !m.warm_writes&&!m.bme_writes&&m.scd_writes==!bad&&iwl8265_link_release(&m.link));
 }
 reset();assert(boot()==IWL_BOOT_REJECTED&&!m.calls&&!m.bme_writes);
 if(argc!=2){puts("PASS: guarded ownership, scheduler deactivated before DMA, and emergency BME containment");return 0;}
 FILE*f=fopen(argv[1],"rb");assert(f&&fread(firmware,1,sizeof firmware,f)==sizeof firmware&&fgetc(f)==EOF);
 fclose(f);
 struct iwl8265_fw_profile profile;
 assert(iwl8265_read_profile(firmware,sizeof firmware,&profile)&&profile.phy_sku==0x00330018&&
        profile.flags==0xfbfb4b7f&&profile.dqa&&profile.nvm_version==3&&profile.command_queue==0);
 assert(iwl8265_interface_value(profile.phy_sku,0x235)==0x9005);
 /* Regression: the FLAGS TLV formerly produced the wrong 0xfc05. */
 assert(iwl8265_interface_value(profile.flags,0x235)==0xfc05);
 radio_sku=profile.phy_sku;
 reset();m.scd=0xff;assert(boot()==IWL_BOOT_ALIVE&&m.transfers==11&&m.fh.ticket==11&&m.stops==1&&
                m.plugs==12&&m.bme_writes==1&&!m.buf_live&&!m.cmd&&!m.held&&!(m.csr[0]&0xff0f)&&
                m.warm_writes==2&&m.csr[0x197c/4]==OLD_WARM&&m.scd_writes==1&&!m.scd);
 reset();m.scd_reactivates=1;
 assert(boot()==IWL_BOOT_QUARANTINED&&!m.issued&&!m.transfers&&m.bme_writes==1&&
        m.buf_live&&m.cmd==0x402&&m.scd==1&&m.scd_writes==0);
 reset();m.warm_fail=1;assert(boot()==IWL_BOOT_START_FAILED&&m.link.stage==IWL_LINK_WARM&&
                             !m.bme_writes&&m.warm_writes==2&&m.csr[0x197c/4]==OLD_WARM&&!m.buf_live);
 reset();m.warm_changed=1;assert(boot()==IWL_BOOT_QUARANTINED&&m.warm_writes==1&&
                                m.csr[0x197c/4]==0x1f80000&&m.buf_live&&!m.cmd);
 for(unsigned f=1;f<=3;f++){
  reset();m.phase_fault=f;
  assert(boot()==IWL_BOOT_QUARANTINED&&m.buf_live&&m.warm_writes==1&&m.csr[0x197c/4]==WARM_PTR);
  assert(!m.issued&&!m.transfers&&!m.stops&&m.bme_writes==1);
  assert(m.fh.rx_ready==(f!=1));
  assert(m.contained_now==(f==3?2u:1u)&&m.cmd==(f==3?0x406:0x402));
  assert(!iwl8265_link_release(&m.link)&&!iwl8265_link_enter(&m.link));
 }
 reset();m.rf=1;assert(boot()==IWL_BOOT_START_FAILED&&m.link.stage==IWL_LINK_RF_BLOCKED&&!m.cmd&&!m.bme_writes);
 reset();m.queues_busy=1;assert(boot()==IWL_BOOT_START_FAILED&&!m.bme_writes&&!m.cmd);
 reset();m.dmar_changed=1;assert(boot()==IWL_BOOT_START_FAILED&&!m.bme_writes&&!m.cmd);
 reset();m.no_reply=1;assert(boot()==IWL_BOOT_ALIVE_TIMEOUT&&m.transfers==11&&m.stops&&!m.buf_live);
 reset();m.stale=1;assert(boot()==IWL_BOOT_START_FAILED&&!m.transfers&&!m.buf_live);
 reset();m.broken=m.unclear=1;
 assert(boot()==IWL_BOOT_QUARANTINED&&m.transfers==1&&m.buf_live&&m.cmd==0x402&&
        m.warm_writes==1&&m.csr[0x197c/4]==WARM_PTR);
 puts("PASS: authentic 8265 image through ownership, 11 transfers, ALIVE, stop and failure containment (register model)");
}
