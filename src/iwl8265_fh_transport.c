#include "iwl8265_fh_transport.h"
enum { CSR_INT=8,CSR_INT_MASK=12,CSR_FH_INT=16,CSR_RESET=0x20,
       INT_TX=1u<<27,INT_FATAL=(1u<<29)|(1u<<25)|(1u<<6),
       FH_TX=3u,FH_ERR=1u<<31, FH_SERVICE=0x1e20,FH_LOAD_STATUS=0x1af0,
       STOP_MASTER=0x200,MASTER_DISABLED=0x100, RELEASE_CPU=0x300c,
       LMPM_CHICK=0xa01ff8, EXTENDED=1, FH_ON=3u<<30 };
static int usable(const struct iwl8265_fh*t){
 if(!t||!t->io||t->closed)return 0;
 const struct iwl8265_fh_io*i=t->io;
 return i->rx.bar_bytes>=0x2000&&i->rx.read&&i->rx.write&&i->rx.wait_us&&i->rx.publish_buffers&&
        i->nic_enter&&i->nic_leave&&i->prph_read&&i->prph_write&&i->bus_master_clear&&i->release_link;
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
static int sample(const struct iwl8265_fh*t,uint32_t*csr,uint32_t*fh){
 return rd(t,CSR_INT,csr)&&rd(t,CSR_FH_INT,fh)&&!(*csr&INT_FATAL)&&!(*fh&FH_ERR);
}
static int clear_tx(struct iwl8265_fh*t){
 uint32_t c=0,f=0;
 if(!sample(t,&c,&f))return 0;
 if((f&FH_TX)&&!wr(t,CSR_FH_INT,f&FH_TX))return 0;
 if((c&INT_TX)&&!wr(t,CSR_INT,INT_TX))return 0;
 return sample(t,&c,&f)&&!(c&INT_TX)&&!(f&FH_TX);
}
static int sticky(struct iwl8265_fh*t,int ok){if(!ok)t->failed=1;return ok;}
static int restore_bank(struct iwl8265_fh*t){
 if(!t->bank_changed)return 1;
 uint32_t current=0;
 if(!t->io->prph_read(ctx(t),LMPM_CHICK,&current)||(current&~EXTENDED)!=t->saved_bank)
  return 0;
 if((current&EXTENDED)&&(!t->io->prph_write(ctx(t),LMPM_CHICK,t->saved_bank)||
    !t->io->prph_read(ctx(t),LMPM_CHICK,&current)||current!=t->saved_bank))return 0;
 t->bank_changed=0;return 1;
}

int iwl8265_fh_start(struct iwl8265_fh*t,const struct iwl8265_rx_layout*r){
 if(!usable(t)||t->failed||t->booting||t->ticket||t->cpu||!r||!t->staging_bus)return 0;
 uint32_t cfg=0;
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 int ok=tx_off(t)&&rd(t,FH_SERVICE,&cfg)&&!(cfg&FH_ON)&&
        wr(t,CSR_INT_MASK,0)&&rd(t,CSR_INT_MASK,&cfg)&&!cfg&&clear_tx(t)&&
        iwl8265_legacy_rx_start(&t->io->rx,r)&&
        /* Device completion gate only: the native link keeps PCI INTx, MSI
           and MSI-X disabled. No CPU interrupt handler is installed. */
        wr(t,CSR_INT_MASK,INT_TX)&&rd(t,CSR_INT_MASK,&cfg)&&cfg==INT_TX&&
        t->io->prph_write(ctx(t),RELEASE_CPU,1u<<24);
 int leave=t->io->nic_leave(ctx(t));
 if(!ok||!leave)return sticky(t,0);
 t->booting=1;t->cpu=1;return 1;
}

int iwl8265_fh_transfer(struct iwl8265_fh*t,const struct iwl8265_chunk*c,
                        const struct iwl8265_fh_write*w,uint32_t*ack){
 if(ack)*ack=0;
 if(!usable(t)||t->failed||!t->booting||!c||!w||!ack||c->cpu!=t->cpu||
    c->ticket!=t->ticket+1||!c->ticket)return 0;
 struct iwl8265_fh_write official[IWL8265_FH_WRITES];
 if(!iwl8265_upload_fh(c,t->staging_bus,official))return sticky(t,0);
 for(unsigned i=0;i<IWL8265_FH_WRITES;i++)
  if(w[i].reg!=official[i].reg||w[i].value!=official[i].value)return sticky(t,0);
 if(!t->io->nic_enter(ctx(t)))return sticky(t,0);
 uint32_t bank=0;
 int armed=0,complete=0;
 int ok=tx_off(t)&&clear_tx(t)&&t->io->prph_read(ctx(t),LMPM_CHICK,&bank)&&bank!=UINT32_MAX&&
        !(bank&EXTENDED);
 if(ok&&c->extended){
  uint32_t current=0;
  t->saved_bank=bank;t->bank_changed=1;
  ok=t->io->prph_write(ctx(t),LMPM_CHICK,bank|EXTENDED)&&
     t->io->prph_read(ctx(t),LMPM_CHICK,&current)&&current==(bank|EXTENDED);
 }
 if(ok)ok=t->io->rx.publish_buffers(ctx(t));
 for(unsigned i=0;ok&&i<IWL8265_FH_WRITES;i++){
  if(i==IWL8265_FH_WRITES-1)armed=1; /* A failing write may still have reached the card. */
  ok=wr(t,w[i].reg,w[i].value);
 }
 /* Poll latched status with PCI INTx disabled by the owning backend.
    Do not use a previously pending reply or any ordinary TX queue. */
 for(unsigned i=0;ok&&i<=10000;i++){
  uint32_t a=0,b=0;
  if(!sample(t,&a,&b)||!tx_off(t)){ok=0;break;}
  if((a&INT_TX)&&(b&FH_TX)){complete=clear_tx(t);break;}
  if(i==10000||!t->io->rx.wait_us(ctx(t),50))break;
 }
 /* On a partial or timed-out transfer, only the shutdown path can
    establish that it is safe to change the SRAM window again. */
 if((!armed||complete)&&!restore_bank(t))ok=0;
 const int leave=t->io->nic_leave(ctx(t));
 if(!ok||!complete||!leave)return sticky(t,0);
 t->ticket=c->ticket;*ack=c->ticket;return 1;
}

int iwl8265_fh_section(struct iwl8265_fh*t,unsigned cpu,unsigned n){
 if(!usable(t)||!t->booting||t->failed||cpu!=t->cpu||!n||n!=t->sections+1||n>(cpu==1?5u:4u))
  return 0;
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
    t->sections!=(cpu==1?5u:4u))return 0;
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
  int master=rd(t,CSR_RESET,&reset)&&wr(t,CSR_RESET,reset|STOP_MASTER);
  for(unsigned i=0;master&&i<=100;i++){
   if(!rd(t,CSR_RESET,&status)){master=0;break;}
   if((status&(STOP_MASTER|MASTER_DISABLED))==(STOP_MASTER|MASTER_DISABLED))break;
   if(i==100||!t->io->rx.wait_us(ctx(t),10)){master=0;break;}
  }
  int bank=service&&master&&restore_bank(t);
  int leave=t->io->nic_leave(ctx(t));
  quiet=masked&&service&&receive&&master&&bank&&leave;
 }
 /* Best effort PCI containment even on uncertain internal state. Never
    report success or free memory solely on the strength of this write. */
 int bus_off=t->io->bus_master_clear(ctx(t));
 int released=quiet&&bus_off&&t->io->release_link(ctx(t));
 t->closed=1;
 return released;
}
