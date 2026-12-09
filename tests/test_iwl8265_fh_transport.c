#include "iwl8265_fh_transport.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct mock {
 uint32_t regs[0x2000/4],bank,scheduler;
 unsigned held,armed,finished,ticks,target,begin_fail,route_fail,clock_fail,ack_fault,stale_stuck,late_summary,no_completion,no_raw;
 unsigned no_master,cleared,restored,bar_writes,buffer_publications,tx_error_reads;
 uint32_t fault_csr,fault_fh;
} m;
static int enter(void*c){(void)c;assert(!m.held);m.held=1;return 1;}
static int leave(void*c){(void)c;assert(m.held);m.held=0;return 1;}
static int read(void*c,uint32_t reg,uint32_t*out){
 (void)c;assert((m.held||reg==8||reg==16)&&reg<sizeof m.regs&&!(reg&3));
 if(reg==0x1eb8)m.tx_error_reads++;
 *out=m.regs[reg/4];return 1;
}
static int write(void*c,uint32_t reg,uint32_t v){
 (void)c;assert(m.held&&reg<sizeof m.regs&&!(reg&3));
 m.bar_writes++;
 if(reg==8||reg==0x10){if(!m.stale_stuck)m.regs[reg/4]&=~v;return 1;}
 if(reg==0x1e20&&v){assert(m.buffer_publications>=2);m.armed++;m.ticks=0;}
 if(reg==0x1c00)m.regs[0x1c44/4]=v?0:1u<<24;
 if(reg==0x20&&(v&0x200)&&!m.no_master)v|=0x100;
 m.regs[reg/4]=v;
 return 1;
}
static int tick(void*c,unsigned us){
 (void)c;assert((m.held&&us==10)||(!m.held&&us==50));
 if(m.regs[0x1e20/4]&&++m.ticks==m.target&&!m.no_completion){
  if(m.fault_csr||m.fault_fh){
   m.regs[8/4]|=m.fault_csr;m.regs[16/4]|=m.fault_fh;return 1;
  }
  if(!m.no_raw)m.regs[0x10/4]|=1;
  if(!m.late_summary&&(m.regs[12/4]&(1u<<27)))m.regs[8/4]|=1u<<27;
  m.finished++;
 }
 return 1;
}
static int publish(void*c){(void)c;m.buffer_publications++;return 1;}
static int p_read(void*c,uint32_t reg,uint32_t*v){
 (void)c;assert(m.held&&(reg==0xa01ff8||reg==IWL8265_SCD_TXFACT));
 *v=reg==IWL8265_SCD_TXFACT?m.scheduler:m.bank;return 1;
}
static int p_write(void*c,uint32_t reg,uint32_t v){
 (void)c;assert(m.held);
 if(reg==0x300c){assert(v==1u<<24);return 1;}
 assert(reg==0xa01ff8);m.bank=v;return 1;
}
static int bus_clear(void*c){(void)c;assert(!m.held);m.cleared++;return 1;}
static int restore(void*c){(void)c;assert(!m.held&&m.cleared&&(m.regs[0x20/4]&0x100));m.restored++;return 1;}
static int begin(void*c,unsigned us){
 (void)c;assert(m.held&&us==IWL_FW_CHUNK_US);return !m.begin_fail;
}
static enum iwl_wait_state poll(void*c,int force){
 (void)c;assert(!m.held);
 if(m.route_fail&&m.ticks>=m.route_fail)return IWL_WAIT_FAULT;
 if(m.clock_fail&&m.ticks>=m.clock_fail)return IWL_WAIT_CLOCK;
 if(force){
  assert(m.regs[8/4]&(1u<<27));
  if(m.ack_fault)return IWL_WAIT_FAULT;
 }
 return m.ticks<IWL_FW_CHUNK_US/IWL_FW_CHUNK_STEP?IWL_WAIT_READY:IWL_WAIT_TIMEOUT;
}
static const struct iwl8265_fh_io io={{0,0x2000,read,write,tick,publish},enter,leave,p_read,p_write,bus_clear,restore,{begin,poll}};
static struct iwl8265_fh t;
static struct iwl8265_chunk ch={.destination=0x41000,.length=4096,.ticket=1,.cpu=1,.extended=1};
static struct iwl8265_fh_write writes[IWL8265_FH_WRITES];
static void fixture_mode(unsigned firmware){
 memset(&m,0,sizeof m);m.target=2;m.regs[0x1c44/4]=1u<<24;
 t=(struct iwl8265_fh){.io=&io,.staging_bus=0x18009000,.firmware_phase=firmware};
 struct iwl8265_rx_layout r={.descriptor_reg=0x180000,.status_reg=0x1800040,.posted=IWL_RX_POST};
 assert(iwl8265_fh_start(&t,&r)&&t.cpu==1&&t.booting&&!m.held);
 assert(iwl8265_upload_fh(&ch,t.staging_bus,writes));
}
static void fixture(void){fixture_mode(IWL8265_INIT);}
int main(void){
 uint32_t ack=0;
 fixture();assert(iwl8265_fh_transfer(&t,&ch,writes,&ack)&&ack==1);
 assert(!m.bank&&m.armed==1&&m.finished==1&&!m.regs[2]&&!m.regs[4]);
 for(unsigned i=1;i<=5;i++)assert(iwl8265_fh_section(&t,1,i));
 assert(iwl8265_fh_cpu_done(&t,1)&&m.regs[0x1af0/4]==0xffff);
 for(unsigned i=1;i<=4;i++)assert(iwl8265_fh_section(&t,2,i));
 assert(iwl8265_fh_cpu_done(&t,2)&&m.regs[0x1af0/4]==UINT32_MAX);
 assert(iwl8265_fh_stop(&t)&&m.restored&&m.cleared&&t.closed&&!iwl8265_fh_stop(&t));
 fixture_mode(IWL8265_RUNTIME);
 for(unsigned i=1;i<4;i++)assert(iwl8265_fh_section(&t,1,i));
 assert(!iwl8265_fh_cpu_done(&t,1));
 assert(iwl8265_fh_section(&t,1,4)&&!iwl8265_fh_section(&t,1,5));
 assert(iwl8265_fh_cpu_done(&t,1)&&m.regs[0x1af0/4]==0xffff);
 for(unsigned i=1;i<=4;i++)assert(iwl8265_fh_section(&t,2,i));
 assert(iwl8265_fh_cpu_done(&t,2)&&m.regs[0x1af0/4]==UINT32_MAX&&iwl8265_fh_stop(&t));
 fixture();m.no_raw=1;
 assert(iwl8265_fh_transfer(&t,&ch,writes,&ack)&&ack==1&&
        t.phase==IWL_FH_COMPLETE&&t.observations==(IWL_FH_DOORBELL|IWL_FH_CSR_SEEN));
 assert(iwl8265_fh_stop(&t));
 fixture();m.late_summary=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&!ack&&m.bank==1&&t.failed&&
        t.phase==IWL_FH_NO_COMPLETION&&t.observations==(IWL_FH_DOORBELL|IWL_FH_RAW_SEEN));
 assert(iwl8265_fh_stop(&t)&&!m.bank);
 fixture();m.no_completion=1;m.no_master=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&m.ticks==100000&&m.bank==1);
 assert(!iwl8265_fh_stop(&t)&&m.cleared&&!m.restored&&m.bank==1);
 fixture();m.target=15700;
 assert(iwl8265_fh_transfer(&t,&ch,writes,&ack)&&m.ticks==15700&&ack==1&&iwl8265_fh_stop(&t));
 fixture();m.begin_fail=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.phase==IWL_FH_CLOCK&&!m.armed&&!m.bank);
 fixture();m.target=20000;m.route_fail=11000;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.phase==IWL_FH_FATAL&&!ack&&
        m.ticks==11000&&iwl8265_fh_stop(&t));
 fixture();m.ack_fault=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.phase==IWL_FH_FATAL&&
        (m.regs[8/4]&(1u<<27))&&!ack&&t.ticket==0&&iwl8265_fh_stop(&t));
 fixture();m.clock_fail=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.phase==IWL_FH_CLOCK&&m.ticks==1&&iwl8265_fh_stop(&t));
 fixture();m.fault_csr=1u<<29;m.fault_fh=1u<<31;m.regs[0x1eb8/4]=0xc0000001;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&!ack&&t.failed&&m.tx_error_reads==1&&!m.held&&
        t.phase==IWL_FH_FATAL&&t.observations==(IWL_FH_DOORBELL|IWL_FH_ERROR_SEEN)&&t.faults==249);
 assert(m.regs[0x1eb8/4]==0xc0000001&&m.bank==1&&iwl8265_fh_stop(&t)&&!m.bank);
 fixture();m.fault_csr=1u<<25;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.faults==2&&!m.tx_error_reads&&iwl8265_fh_stop(&t));
 fixture();m.fault_csr=1u<<6;m.fault_fh=1u<<31;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.faults==12&&!m.tx_error_reads&&iwl8265_fh_stop(&t));
 fixture();m.fault_csr=1u<<29;m.regs[0x1eb8/4]=UINT32_MAX;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&t.faults==1&&m.tx_error_reads==1&&iwl8265_fh_stop(&t));
 fixture();m.stale_stuck=1;m.regs[2]=1u<<27;m.regs[4]=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&!m.armed&&!m.bank);
 fixture();m.regs[0x1d00/4]=1u<<31;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&!m.armed);
 fixture();m.scheduler=1;
 assert(!iwl8265_fh_stop(&t)&&m.cleared&&!m.restored);
 fixture();m.regs[0x1d40/4]=1u<<31;
 assert(!iwl8265_fh_stop(&t)&&m.cleared&&!m.restored);
 fixture();writes[2].value^=1;
 assert(!iwl8265_fh_transfer(&t,&ch,writes,&ack)&&!m.armed);
 puts("PASS: fresh service completion, delayed replies, timeout, late path faults, and guarded master shutdown");
}
