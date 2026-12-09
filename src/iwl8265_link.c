#include "iwl8265_link.h"
#include "iwl8265_fw_profile.h"
enum { P_IO=1,P_MEM=2,P_MASTER=4,P_INTX_OFF=0x400,
       IFACE=0x000,INT=0x008,MASK=0x00c,FH_INT=0x010,RESET=0x020,GP=0x024,REV=0x028,
       GIO=0x03c,GP1=0x054,GP1_CLR=0x05c,MBOX=0x088,CHICKEN=0x100,HPET=0x240,
       SKU_MASK=0xff0f, FW_RF_BLOCK=2, FW_CMD_BLOCK=4,
       PH_W=0x444,PH_R=0x448,PH_DW=0x44c,PH_DR=0x450,
       READY=1u<<22,ME_OWN=1u<<25,PREPARE=1u<<27,PERSIST=1u<<30,
       WRONG_OWNER=ME_OWN|PREPARE|PERSIST,
       CLOCK=1u,INIT=4u,REQUEST=8u,ASLEEP=16u,RF_ALLOWED=1u<<27,
       SW_RESET=0x80,MASTER_DISABLED=0x100,STOP_MASTER=0x200,
       RX_CFG=0x1c00,RX_STATUS=0x1c44,RX_IDLE=1u<<24,FH_SERVICE=0x1e20,FH_WARM=0x197c,
       ACTIVE=3u<<30 };
static void*ctx(const struct iwl8265_link*l){return l->io->rx.ctx;}
static int read(const struct iwl8265_link*l,uint32_t reg,uint32_t*v){
 return l->io->rx.read(ctx(l),reg,v)&&*v!=UINT32_MAX;
}
static int write(const struct iwl8265_link*l,uint32_t reg,uint32_t v){
 return l->io->rx.write(ctx(l),reg,v);
}
static int wait(const struct iwl8265_link*l,unsigned us){return l->io->rx.wait_us(ctx(l),us);}
static int poll(const struct iwl8265_link*l,uint32_t reg,uint32_t mask,uint32_t desired,unsigned n){
 for(unsigned i=0;i<=n;i++){
  uint32_t v=0;
  if(!read(l,reg,&v))return 0;
  if((v&mask)==desired)return 1;
  if(i==n||!wait(l,10))return 0;
 }
 return 0;
}
static int modify(const struct iwl8265_link*l,uint32_t reg,uint32_t mask,uint32_t desired){
 uint32_t v=0,after=0;
 return read(l,reg,&v)&&((v&mask)==desired||
        (write(l,reg,(v&~mask)|desired)&&read(l,reg,&after)&&(after&mask)==desired));
}
static int command(const struct iwl8265_link*l,uint16_t expected){
 uint16_t v=0;
 return l->io->command(ctx(l),&v)&&v==expected;
}
static int owned(const struct iwl8265_link*l){
 uint32_t v=0;
 return read(l,IFACE,&v)&&(v&(WRONG_OWNER|READY))==READY;
}
static int take_nic(const struct iwl8265_link*l){
 uint32_t v=0;
 return read(l,IFACE,&v)&&!(v&WRONG_OWNER)&&
        ((v&READY)||write(l,IFACE,v|READY))&&
        poll(l,IFACE,WRONG_OWNER|READY,READY,5)&&write(l,MBOX,1u<<5);
}
static int queues_quiet(const struct iwl8265_link*l){
 uint32_t v=0;
 for(unsigned q=0;q<8;q++)
  if(!read(l,0x1d00+q*0x20,&v)||(v&ACTIVE))return 0;
 return read(l,FH_SERVICE,&v)&&!(v&ACTIVE)&&read(l,RX_CFG,&v)&&!(v&ACTIVE)&&
        poll(l,RX_STATUS,RX_IDLE,RX_IDLE,100);
}

int iwl8265_link_prepare(struct iwl8265_link*l,const struct iwl8265_link_io*i,uint32_t phy_sku){
 if(!l||l->io||!phy_sku||!i||i->rx.bar_bytes!=8192||!i->rx.read||!i->rx.write||
    !i->rx.wait_us||!i->command||!i->change||!i->dma_allowed||!i->contain)return 0;
 l->io=i;l->stage=IWL_LINK_PCI;
 if(!i->command(ctx(l),&l->old)||(l->old&(P_IO|P_MASTER))||l->old==UINT16_MAX)return 0;
 l->pio=l->old|P_MEM|P_INTX_OFF;l->dma=l->pio|P_MASTER;
 l->modified=1; /* Even a failed config write may have reached the card. */
 if((l->old!=l->pio&&!i->change(ctx(l),l->old,l->pio))||!command(l,l->pio))return 0;
 l->stage=IWL_LINK_CSR;
 uint32_t rev=0;
 if(!read(l,REV,&rev)||(rev&0xfff0u)!=0x0230u||
    !read(l,IFACE,&l->iface)||!read(l,GP,&l->gp)||(l->gp&REQUEST))return 0;
 l->stage=IWL_LINK_OWNER;
 if(l->iface&WRONG_OWNER)return 0;
 if(!take_nic(l))return 0; /* Never set PREPARE/WAKE_ME or force an NMI. */
 l->settled=1;
 l->stage=IWL_LINK_RESET;
 uint32_t rst=0;
 if(!read(l,RESET,&rst)||!write(l,MASK,0)||!write(l,RESET,SW_RESET)||
    !wait(l,5500)||!command(l,l->pio)||!take_nic(l))return 0;
 l->stage=IWL_LINK_CLOCK;
 if(!modify(l,CHICKEN,0x800000,0x800000)||!modify(l,HPET,0xffff0000,0xffff0000)||
    !modify(l,IFACE,1u<<19,1u<<19)||!modify(l,GIO,2,2)||
    !modify(l,GP,INIT,INIT)||!poll(l,GP,CLOCK|ASLEEP,CLOCK,2500))return 0;
 uint32_t gp=0;
 if(!read(l,GP,&gp)||!(gp&RF_ALLOWED)){l->stage=IWL_LINK_RF_BLOCKED;return 0;}
 /* Caller passed PHY_SKU from the authenticated API-36 image. The FLAGS
    TLV must not drive radio settings. Preserve unrelated ownership bits. */
 l->stage=IWL_LINK_SKU;
 uint32_t current=0,handshake=0;
 if(!read(l,IFACE,&current)||(current&(READY|WRONG_OWNER))!=READY)return 0;
 l->sku_before=current&SKU_MASK;
 l->sku_changed=1;
 if(!modify(l,IFACE,SKU_MASK,iwl8265_interface_value(phy_sku,rev)))return 0;
 /* This is the firmware command mailbox, not the physical RF switch.
    Refuse to arm DMA if the switch changed or either handshake sticks. */
 l->stage=IWL_LINK_MAILBOX;
 if(!write(l,GP1_CLR,FW_RF_BLOCK|FW_CMD_BLOCK)||!read(l,GP1,&handshake)||
    (handshake&(FW_RF_BLOCK|FW_CMD_BLOCK))||!read(l,GP,&gp))return 0;
 if(!(gp&RF_ALLOWED)){l->stage=IWL_LINK_RF_BLOCKED;return 0;}
 return 1;
}

int iwl8265_link_enter(struct iwl8265_link*l){
 if(!l||!l->settled||l->stopped||l->held||!command(l,l->armed?l->dma:l->pio)||!owned(l))
  return 0;
 uint32_t gp=0;
 if(!read(l,GP,&gp)||(gp&REQUEST))return 0;
 l->held=1; /* Track a possible write even when readback/poll fails. */
 if(modify(l,GP,REQUEST,REQUEST)&&wait(l,2)&&poll(l,GP,REQUEST|CLOCK|ASLEEP,REQUEST|CLOCK,1500))
  return 1;
 (void)iwl8265_link_leave(l);
 return 0;
}

int iwl8265_link_leave(struct iwl8265_link*l){
 if(!l||!l->held||!owned(l)||
    (!command(l,l->pio)&&!command(l,l->dma))||!modify(l,GP,REQUEST,0))return 0;
 l->held=0;return 1;
}

/* Only this pre-DMA path can write the SCD FIFO gate. The reference
 * 8265 drivers leave it inactive until after firmware ALIVE. The service
 * channel has its own dedicated DMA descriptor, not an SCD FIFO. */
static int stop_scheduler(const struct iwl8265_link*l){
 const unsigned a=(3u<<24)|(IWL8265_SCD_TXFACT&0xfffffu);
 uint32_t v=0;
 return l->held&&!l->armed&&l->settled&&command(l,l->pio)&&owned(l)&&
        write(l,PH_R,a)&&read(l,PH_DR,&v)&&!(v&~0xffu)&&
        (!v||(write(l,PH_W,a)&&write(l,PH_DW,0)&&
              write(l,PH_R,a)&&read(l,PH_DR,&v)&&!v))&&
        command(l,l->pio)&&owned(l);
}

int iwl8265_link_arm(struct iwl8265_link*l,uint64_t warm_bus){
 if(!l||l->attempted||l->kw_written||(l->stage!=IWL_LINK_MAILBOX&&l->stage!=IWL_LINK_RX_POINTERS&&l->stage!=IWL_LINK_ROUTE)||
    !warm_bus||(warm_bus&4095)||warm_bus>(1ULL<<32)-4096)return 0;
 l->stage=IWL_LINK_ASLEEP;
 if(!iwl8265_link_enter(l))return 0;
 l->stage=IWL_LINK_QUEUES;
 int ok=queues_quiet(l)&&command(l,l->pio);
 if(ok){
  l->stage=IWL_LINK_SCHEDULER;
  ok=stop_scheduler(l);
 }
 if(ok){
  /* Intel's legacy FH needs its own aligned coherent page even when only
     the service/receive engines are used. Install with BME still off. */
  l->stage=IWL_LINK_WARM;
  uint32_t after=0;
  ok=read(l,FH_WARM,&l->kw_previous);
  if(ok){
   l->kw_ours=(uint32_t)(warm_bus>>4);
   l->kw_written=1; /* A write can reach the device even if it reports failure. */
   ok=write(l,FH_WARM,l->kw_ours)&&read(l,FH_WARM,&after)&&after==l->kw_ours;
  }
 }
 const int released=iwl8265_link_leave(l);
 if(!ok||!released||!owned(l)||!command(l,l->pio))return 0;
 l->stage=IWL_LINK_DMA_POLICY;
 if(!l->io->dma_allowed(ctx(l)))return 0;
 l->stage=IWL_LINK_MASTER;l->attempted=1;
 if(!l->io->change(ctx(l),l->pio,l->dma)||!command(l,l->dma))return 0;
 l->armed=1;return 1;
}

int iwl8265_link_prph_read(struct iwl8265_link*l,uint32_t a,uint32_t*out){
 return l&&l->held&&l->armed&&out&&(a==0xa01ff8||a==IWL8265_SCD_TXFACT)&&
        write(l,PH_R,(3u<<24)|(a&0xfffffu))&&read(l,PH_DR,out);
}

int iwl8265_link_prph_write(struct iwl8265_link*l,uint32_t a,uint32_t v){
 if(!l||!l->held||!l->armed||(a!=0xa01ff8&&(a!=0x300c||v!=1u<<24)))return 0;
 uint32_t flush=0;
 return write(l,PH_W,(3u<<24)|(a&0xfffffu))&&write(l,PH_DW,v)&&read(l,GP,&flush);
}

int iwl8265_link_bus_off(struct iwl8265_link*l){
 if(!l||!l->io||!l->modified)return 1;
 uint16_t now=0;
 if(!l->io->command(ctx(l),&now)){
  if(l->attempted&&l->io->contain(ctx(l),l->dma,l->pio))l->armed=0;
  return 0; /* Containment alone is not verified release. */
 }
 if(now==l->old||now==l->pio){l->armed=0;return 1;}
 if(!l->attempted||now!=l->dma)return 0;
 if(!l->io->change(ctx(l),l->dma,l->pio)||!command(l,l->pio)){
  if(l->io->contain(ctx(l),l->dma,l->pio))l->armed=0;
  return 0;
 }
 l->armed=0;return 1;
}

int iwl8265_link_emergency(struct iwl8265_link*l){
 if(!l||!l->io||l->stopped||!l->attempted)return 0;
 const int off=l->io->contain(ctx(l),l->dma,l->pio);
 if(off)l->armed=0;
 l->stopped=1; /* Only the power-off path may retire this session. */
 return off;
}

static int restore_warm(struct iwl8265_link*l){
 if(!l->kw_written)return 1;
 if(l->armed||!command(l,l->pio)||!iwl8265_link_enter(l))return 0;
 uint32_t current=0,after=0;
 /* Never overwrite a pointer that unexpectedly changed while the card ran. */
 int ok=read(l,FH_WARM,&current)&&
        (current==l->kw_previous||(current==l->kw_ours&&
          write(l,FH_WARM,l->kw_previous)&&read(l,FH_WARM,&after)&&after==l->kw_previous));
 int left=iwl8265_link_leave(l);
 if(ok&&left)l->kw_written=0;
 return ok&&left;
}
int iwl8265_link_release(struct iwl8265_link*l){
 if(!l||!l->io||l->stopped)return 0;
 if(!l->modified)return 1; /* Failed before changing any PCI or NIC state. */
 int good=1;
 if(command(l,l->pio)){
  if(l->held&&!iwl8265_link_leave(l))good=0;
  if(!restore_warm(l))good=0;
  if(l->sku_changed&&(!owned(l)||!modify(l,IFACE,SKU_MASK,l->sku_before)))good=0;
  if(l->settled&&(!owned(l)||!modify(l,GP,INIT,l->gp&INIT)))good=0;
  if(l->pio!=l->old&&(!l->io->change(ctx(l),l->pio,l->old)||!command(l,l->old)))good=0;
 }else if(!command(l,l->old)||l->settled)good=0;
 l->stopped=1;
 return good;
}

int iwl8265_init_register(uint32_t n,int writing){
 switch(n){
 case 0:case 8:case 0xc:case 0x10:case 0x20:case 0x24:
 case 0x3c:case 0x100:case 0x240:return 1;
 case 0x28:case 0x54:case 0x450:case 0x1eb8:return !writing;
 case 0x5c:case 0x88:case 0x444:case 0x448:case 0x44c:return writing;
 case 0x197c:case 0x1af0:case 0x1bc0:case 0x1bc4:case 0x1bc8:case 0x1bcc:
 case 0x1c00:case 0x1c08:case 0x1c10:case 0x1e20:return 1;
 case 0x1c44:return !writing;
 case 0x19c8:case 0x1948:case 0x194c:case 0x1e28:return writing;
 }
 return !writing&&n>=0x1d00&&n<=0x1de0&&!((n-0x1d00)%0x20);
}
