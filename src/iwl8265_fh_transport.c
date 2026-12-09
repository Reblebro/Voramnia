#include "iwl8265_fh_transport.h"
enum { CSR_INT=8,CSR_INT_MASK=12,CSR_FH_INT=16,CSR_RESET=0x20,
       INT_TX=1u<<27,INT_HW=1u<<29,INT_SW=1u<<25,INT_THERMAL=1u<<6,
       INT_FATAL=INT_HW|INT_SW|INT_THERMAL,FH_TX_ERROR=0x1eb8,
       FH_TX=3u,FH_ERR=1u<<31, FH_SERVICE=0x1e20,FH_LOAD_STATUS=0x1af0,
       STOP_MASTER=0x200,MASTER_DISABLED=0x100, RELEASE_CPU=0x300c,
       LMPM_CHICK=0xa01ff8, EXTENDED=1, FH_ON=3u<<30 };
static int usable(const struct iwl8265_fh*t){
 if(!t||!t->io||t->closed)return 0;
 const struct iwl8265_fh_io*i=t->io;
 return i->rx.bar_bytes>=0x2000&&i->rx.read&&i->rx.write&&i->rx.wait_us&&i->rx.publish_buffers&&
        i->nic_enter&&i->nic_leave&&i->prph_read&&i->prph_write&&i->bus_master_clear&&i->release_link&&
        i->wait.begin&&i->wait.poll;
}
static void* ctx(const struct iwl8265_fh*t){return t->io->rx.ctx;}
static int rd(const struct iwl8265_fh*t,uint32_t reg,uint32_t*v){
 return t->io->rx.read(ctx(t),reg,v)&&*v!=UINT32_MAX;
}
static int wr(const struct iwl8265_fh*t,uint32_t reg,uint32_t val){return t->io->rx.write(ctx(t),reg,val);}
static int tx_off(const struct iwl8265_fh*t){
 uint32_t v;
 for(unsigned i=0;i<8;i++)if(!rd(t,0x1d00+0x20*i,&v)||(v&FH_ON))return 0;
 return 1;
}
static unsigned expected_sections(const struct iwl8265_fh*t,unsigned cpu){
 if(cpu==1)return t->firmware_phase==IWL8265_RUNTIME?4:5;
 return 4;
}
static int scheduler_quiet(const struct iwl8265_fh*t){
 uint32_t active=UINT32_MAX;
 return t->io->prph_read(ctx(t),IWL8265_SCD_TXFACT,&active)&&!active;
}
static int sample(const struct iwl8265_fh*t,uint32_t*csr,uint32_t*fh){
 return rd(t,CSR_INT,csr)&&rd(t,CSR_FH_INT,fh)&&!(*csr&INT_FATAL)&&!(*fh&FH_ERR);
}
static void record_fault(struct iwl8265_fh*t,uint32_t csr,uint32_t fh,int acquired){
 if(csr&INT_HW)t->faults|=1;
 if(csr&INT_SW)t->faults|=2;
 if(csr&INT_THERMAL)t->faults|=4;
 if(fh&FH_ERR)t->faults|=8;
 if((t->faults&9)&&!(t->faults&4)){
  const int lease=acquired||t->io->nic_enter(ctx(t));
  uint32_t err=0;
  if(lease&&rd(t,FH_TX_ERROR,&err)){
   t->faults|=16;
   if(err&(1u<<31))t->faults|=32;
   if(err&(1u<<30))t->faults|=64;
   if(err&0x1feffu)t->faults|=128;
  }
  if(lease&&!acquired)(void)t->io->nic_leave(ctx(t));
 }
}
static int clear_tx(struct iwl8265_fh*t){
 uint32_t c=0,f=0;
 const int csr_ok=rd(t,CSR_INT,&c),fh_ok=rd(t,CSR_FH_INT,&f);
 if(!csr_ok||!fh_ok||(c&INT_FATAL)||(f&FH_ERR)){
  record_fault(t,csr_ok?c:0,fh_ok?f:0,1);return 0;
 }
 if((f&FH_TX)&&!wr(t,CSR_FH_INT,f&FH_TX))return 0;
 if((c&INT_TX)&&!wr(t,CSR_INT,INT_TX))return 0;
 return sample(t,&c,&f)&&!(c&INT_TX)&&!(f&FH_TX);
}
static int sticky(struct iwl8265_fh*t,int ok){if(!ok)t->failed=1;return ok;}
static int wait_failed(struct iwl8265_fh*t,enum iwl_wait_state pending){
 t->phase=pending==IWL_WAIT_TIMEOUT?IWL_FH_NO_COMPLETION:
          pending==IWL_WAIT_FAULT?IWL_FH_FATAL:IWL_FH_CLOCK;
 return sticky(t,0);
}
static int restore_bank(struct iwl8265_fh*t){
 if(!t->bank_changed)return 1;
 uint32_t current=0;
 if(!t->io->prph_read(ctx(t),LMPM_CHICK,&current)||(current&~EXTENDED)!=t->saved_bank)
  return 0;
 if((current&EXTENDED)&&(!t->io->prph_write(ctx(t),LMPM_CHICK,t->saved_bank)||
    !t->io->prph_read(ctx(t),LMPM_CHICK,&current)||current!=t->saved_bank))return 0;
 t->bank_changed=0;return 1;
}

int iwl8265_fh_prime_receive(struct iwl8265_fh*t,const struct iwl8265_rx_layout*r){
 if(!usable(t)||t->failed||t->booting||t->rx_primed||t->rx_ready||t->ticket||t->cpu||!r||!t->staging_bus||t->firmware_phase>IWL8265_RUNTIME)return 0;
 uint32_t setting=0;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 const int ok=tx_off(t)&&rd(t,FH_SERVICE,&setting)&&!(setting&FH_ON)&&
        wr(t,CSR_INT_MASK,0)&&rd(t,CSR_INT_MASK,&setting)&&!setting&&clear_tx(t)&&
        iwl8265_legacy_rx_prime(&t->io->rx,r);
 const int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->rx_primed=1;
 return 1;
}

int iwl8265_fh_activate_receive(struct iwl8265_fh*t,const struct iwl8265_rx_layout*r,int (*clock)(void*)){
 if(!usable(t)||t->failed||t->booting||!t->rx_primed||t->rx_ready||t->ticket||t->cpu)return 0;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 uint32_t cfg=0;
 const int ok=tx_off(t)&&rd(t,CSR_INT_MASK,&cfg)&&!cfg&&clear_tx(t)&&
        iwl8265_legacy_rx_activate(&t->io->rx,r,clock);
 const int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->rx_ready=1;return 1;
}

int iwl8265_fh_start_receive(struct iwl8265_fh*t,const struct iwl8265_rx_layout*r){
 return iwl8265_fh_prime_receive(t,r)&&iwl8265_fh_activate_receive(t,r,0);
}

int iwl8265_fh_release_cpu(struct iwl8265_fh*t){
 if(!usable(t)||t->failed||t->booting||!t->rx_ready||t->ticket||t->cpu)return 0;
 uint32_t setting=0;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 const int ok=tx_off(t)&&rd(t,FH_SERVICE,&setting)&&!(setting&FH_ON)&&
        scheduler_quiet(t)&&rd(t,CSR_INT_MASK,&setting)&&!setting&&clear_tx(t)&&
        /* Device completion gate only; PCI interrupts remain disabled. */
        wr(t,CSR_INT_MASK,INT_TX)&&rd(t,CSR_INT_MASK,&setting)&&setting==INT_TX&&
        t->io->prph_write(ctx(t),RELEASE_CPU,1u<<24);
 const int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->booting=1;t->cpu=1;return 1;
}

int iwl8265_fh_start(struct iwl8265_fh*t,const struct iwl8265_rx_layout*r){
 return iwl8265_fh_start_receive(t,r)&&iwl8265_fh_release_cpu(t);
}

int iwl8265_fh_transfer(struct iwl8265_fh*t,const struct iwl8265_chunk*c,
                        const struct iwl8265_fh_write*w,uint32_t*ack){
 if(ack)*ack=0;
 if(!usable(t)||t->failed||!t->booting||!c||!w||!ack||c->cpu!=t->cpu||
    c->ticket!=t->ticket+1||!c->ticket)return 0;
 t->phase=IWL_FH_PLAN;t->observations=t->faults=0;
 struct iwl8265_fh_write official[IWL8265_FH_WRITES];
 if(!iwl8265_upload_fh(c,t->staging_bus,official))return sticky(t,0);
 for(unsigned i=0;i<IWL8265_FH_WRITES;i++)
  if(w[i].reg!=official[i].reg||w[i].value!=official[i].value)return sticky(t,0);

 t->phase=IWL_FH_LEASE;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 unsigned may_be_armed=0;
 t->phase=IWL_FH_OTHER_TX;
 if(!tx_off(t))goto before;
 t->phase=IWL_FH_STALE;
 if(!clear_tx(t))goto before;
 uint32_t bank=0,mask=0;
 t->phase=IWL_FH_BANK;
 if(!t->io->prph_read(ctx(t),LMPM_CHICK,&bank)||bank==UINT32_MAX||(bank&EXTENDED))goto before;
 if(c->extended){
  uint32_t current=0;
  t->saved_bank=bank;t->bank_changed=1;
  if(!t->io->prph_write(ctx(t),LMPM_CHICK,bank|EXTENDED)||
     !t->io->prph_read(ctx(t),LMPM_CHICK,&current)||current!=(bank|EXTENDED))goto before;
 }
 t->phase=IWL_FH_BUFFER;
 if(!t->io->rx.publish_buffers(ctx(t)))goto before;
 t->phase=IWL_FH_DESCRIPTOR;
 for(unsigned i=0;i<IWL8265_FH_WRITES;i++){
  if(i==IWL8265_FH_WRITES-1){
   if(!t->io->wait.begin(ctx(t),IWL_FW_CHUNK_US)){t->phase=IWL_FH_CLOCK;goto before;}
   may_be_armed=1;
  }
  if(!wr(t,w[i].reg,w[i].value))goto before;
 }
 t->observations|=IWL_FH_DOORBELL;
 /* The legacy Intel transport releases MAC_ACCESS_REQ after launching a
    transfer. Poll only the always-accessible CSR latch while it is clear. */
 t->phase=IWL_FH_LEAVE;
 if(!t->io->nic_leave(ctx(t)))return sticky(t,0);

 for(unsigned i=0;i<=IWL_FW_CHUNK_US/IWL_FW_CHUNK_STEP;i++){
  enum iwl_wait_state pending=t->io->wait.poll(ctx(t),0);
  if(pending!=IWL_WAIT_READY)return wait_failed(t,pending);
  uint32_t csr=0,fh=0;
  const int csr_ok=rd(t,CSR_INT,&csr),fh_ok=rd(t,CSR_FH_INT,&fh);
  if(!csr_ok||!fh_ok){
   if(csr_ok||fh_ok)record_fault(t,csr_ok?csr:0,fh_ok?fh:0,0);
   if(t->faults)t->observations|=IWL_FH_ERROR_SEEN;
   t->phase=IWL_FH_FATAL;return sticky(t,0);
  }
  if(csr&INT_TX)t->observations|=IWL_FH_CSR_SEEN;
  if(fh&FH_TX)t->observations|=IWL_FH_RAW_SEEN;
  if((csr&INT_FATAL)||(fh&FH_ERR)){
   t->observations|=IWL_FH_ERROR_SEEN;t->phase=IWL_FH_FATAL;
   record_fault(t,csr,fh,0);
   return sticky(t,0);
  }
  /* Upstream's non-ICT flow-handler completion uses the fresh CSR TX
     summary. The raw FH bits may be absent; raw FH alone is insufficient. */
  if(csr&INT_TX){
   pending=t->io->wait.poll(ctx(t),1);
   if(pending!=IWL_WAIT_READY)return wait_failed(t,pending);
   t->phase=IWL_FH_ACK_LEASE;
   if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
   t->phase=IWL_FH_ACK_CLEAR;
   uint32_t current=0,raw=0;
   if(!tx_off(t)||!rd(t,CSR_INT_MASK,&mask)||mask!=INT_TX||
      !sample(t,&current,&raw)||!(current&INT_TX)||
      !wr(t,CSR_INT,INT_TX)||!wr(t,CSR_FH_INT,FH_TX)||
      !sample(t,&current,&raw)||(current&INT_TX)||(raw&FH_TX))goto before;
   t->phase=IWL_FH_BANK_RESTORE;
   if(!restore_bank(t))goto before;
   t->phase=IWL_FH_ACK_LEAVE;
   if(!t->io->nic_leave(ctx(t)))return sticky(t,0);
   t->ticket=c->ticket;*ack=c->ticket;t->phase=IWL_FH_COMPLETE;return 1;
  }
  if(i==IWL_FW_CHUNK_US/IWL_FW_CHUNK_STEP){t->phase=IWL_FH_NO_COMPLETION;return sticky(t,0);}
  if(!t->io->rx.wait_us(ctx(t),IWL_FW_CHUNK_STEP)){t->phase=IWL_FH_CLOCK;return sticky(t,0);}
 }
 return sticky(t,0);

before:
 /* If the service request may have been issued, only verified shutdown
    can release the bank on this failing path, and no buffer is reused. */
 if(!may_be_armed&&!restore_bank(t))t->phase=IWL_FH_BANK_RESTORE;
 if(!t->io->nic_leave(ctx(t)))t->phase=IWL_FH_ACK_LEAVE;
 return sticky(t,0);
}

int iwl8265_fh_section(struct iwl8265_fh*t,unsigned cpu,unsigned n){
 if(!usable(t)||!t->booting||t->failed||cpu!=t->cpu||!n||n!=t->sections+1||n>expected_sections(t,cpu))
  return 0;
 t->phase=IWL_FH_SECTION;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 unsigned shift=cpu==1?0:16;
 uint32_t val=0;
 int ok=rd(t,FH_LOAD_STATUS,&val)&&wr(t,FH_LOAD_STATUS,val|(((1u<<n)-1)<<shift));
 int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->sections=n;return 1;
}
int iwl8265_fh_cpu_done(struct iwl8265_fh*t,unsigned cpu){
 if(!usable(t)||!t->booting||t->failed||cpu!=t->cpu||cpu<1||cpu>2||
    t->sections!=expected_sections(t,cpu))return 0;
 t->phase=IWL_FH_SECTION;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 int ok=wr(t,FH_LOAD_STATUS,cpu==1?0xffffu:UINT32_MAX);
 int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->cpu++;t->sections=0;return 1;
}

int iwl8265_fh_stop(struct iwl8265_fh*t){
 if(!usable(t))return 0;
 int quiet=0;
 if(t->io->nic_enter(ctx(t))){
  uint32_t reset=0,status=0;
  int masked=wr(t,CSR_INT_MASK,0)&&rd(t,CSR_INT_MASK,&status)&&!status;
  int service=wr(t,FH_SERVICE,0)&&rd(t,FH_SERVICE,&status)&&!(status&FH_ON);
  int receive=iwl8265_legacy_rx_stop(&t->io->rx);
  int scheduler=scheduler_quiet(t)&&tx_off(t);
  int master=rd(t,CSR_RESET,&reset)&&wr(t,CSR_RESET,reset|STOP_MASTER);
  for(unsigned i=0;master&&i<=100;i++){
   if(!rd(t,CSR_RESET,&status)){master=0;break;}
   if((status&(STOP_MASTER|MASTER_DISABLED))==(STOP_MASTER|MASTER_DISABLED))break;
   if(i==100||!t->io->rx.wait_us(ctx(t),10)){master=0;break;}
  }
  int bank=service&&master&&restore_bank(t);
  int leave=t->io->nic_leave(ctx(t));
  quiet=masked&&service&&receive&&scheduler&&master&&bank&&leave;
 }
 /* Best effort PCI containment even on uncertain internal state. Never
    report success or free memory solely on the strength of this write. */
 int bus_off=t->io->bus_master_clear(ctx(t));
 int released=quiet&&bus_off&&t->io->release_link(ctx(t));
 t->closed=1;
 return released;
}
