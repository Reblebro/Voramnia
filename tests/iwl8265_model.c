#include "iwl8265_model.h"
#include "iwl8265_command.h"
#include "iwl8265_init_rx.h"
#include "iwl8265_join_transport.h"
#include <string.h>

/* Bar offsets and indirect register addresses used by the native driver. */
enum {
 CSR_IFACE=0x000, CSR_INT=0x008, CSR_MASK=0x00c, CSR_FH_INT=0x010,
 CSR_RESET=0x020, CSR_GP=0x024, CSR_REV=0x028, CSR_GIO=0x03c,
 CSR_GP1=0x054, CSR_GP1_CLR=0x05c, CSR_MBOX=0x088, CSR_CHICKEN=0x100,
 CSR_HPET=0x240, PH_W=0x444, PH_R=0x448, PH_DW=0x44c, PH_DR=0x450,
 TX_KICK=0x460, FH_WARM=0x197c, FH_LOAD_STATUS=0x1af0,
 RX_STATUS_WR=0x1bc0, RX_DESC=0x1bc4, RX_POST=0x1bc8, RX_READ=0x1bcc,
 RX_CONFIG=0x1c00, RX_PRIVATE_POST=0x1c08, RX_FLUSH=0x1c10, RX_STATUS=0x1c44,
 FH_DESC_DEST=0x19c8, FH_DESC_DMA=0x1948, FH_DESC_LEN=0x194c,
 FH_DESC_CTL=0x1e28, FH_SERVICE=0x1e20, FH_TX_ERROR=0x1eb8,
 TX_BASE0=0x19d0, TX_BASE4=0x19e0, TX_BASE5=0x19e4,
 TX_DMA0=0x1d00, TX_DMA1=0x1d20, TX_DMA3=0x1d60, TX_DMA7=0x1de0,
 TX_IDLE=0x1eb0,
 SCD_SRAM=0xa02c00, SCD_DRAM=0xa02c08, SCD_FACT=0xa02c10, SCD_ACTIVE=0xa02c14,
 SCD_WR0=0xa02c18, SCD_WR4=0xa02c28, SCD_WR5=0xa02c2c, SCD_RD0=0xa02c68,
 SCD_RD4=0xa02c78, SCD_RD5=0xa02c7c, SCD_CHAIN=0xa02ce8, SCD_STATUS0=0xa02d0c,
 SCD_GP=0xa02da8, SCD_CHAIN_EXT=0xa02e44, SCD_AGGR=0xa02e48, SCD_ENABLE=0xa02e54,
 LMPM_CHICK=0xa01ff8, RELEASE_CPU=0x300c
};
enum {
 P_MEM=2, P_MASTER=4, P_INTX_OFF=0x400,
 IFACE_READY=1u<<22, IFACE_WRONG=(1u<<25)|(1u<<27)|(1u<<30),
 GP_CLOCK=1u, GP_REQUEST=8u, GP_INIT=4u, GP_ASLEEP=16u, GP_RF=1u<<27,
 RX_IDLE=1u<<24, RX_ACTIVE=1u<<31, RX_ENABLE=3u<<30, RX_CONFIG_VALUE=0x80801114u,
 TX_ON=0x80000008u, INT_TX=1u<<27, FH_TX=1u, FH_ON=3u<<30,
 SERVICE_ARM=0x80100000u, UPLOAD_CTL=0x00101003u,
 SCD_FIFO=0x80u, SCD_Q0_ACTIVE=0x1fu,
 TX_IDLE_1=0x02020000u, TX_IDLE_3=0x08080000u, TX_IDLE_7=0x80800000u,
 TX7_OFF=0, TX1_OFF=0x20, TX3_OFF=0x60
};
static uint32_t get32(const uint8_t*p){
 return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static unsigned get16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void put16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t*p,uint32_t v){
 p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);
}
static void fault(struct iwl8265_model*m,uint32_t f){if(m)m->faults|=f;}
static int sram_offset(uint32_t addr,size_t len,size_t*out){
 /* Windows exercised by the pinned API-36 INIT image and the driver's
  * indirect register path: SMEM, DCCM, EXT, low SRAM, plus the CPU2
  * upload destinations at 0xc0080000, 0xc0880000, and 0x80458000. */
 static const struct {uint32_t base,limit;size_t offset;} windows[]={
  {0x400000u,0x468000u,0x00000u},
  {0x800000u,0x818000u,0x68000u},
  {0x040000u,0x058000u,0x80000u},
  {0x000000u,0x040000u,0x98000u},
  {0xc0080000u,0xc0090000u,0xd8000u},
  {0xc0880000u,0xc0888000u,0xe8000u},
  {0x80458000u,0x80468000u,0xf0000u},
 };
 for(unsigned i=0;i<sizeof windows/sizeof windows[0];i++){
  const uint32_t base=windows[i].base,limit=windows[i].limit;
  if(addr<base||addr>=limit)continue;
  const uint64_t a=addr-base;
  const size_t span=limit-base;
  if(!len||a>span||len>span-(size_t)a||
     windows[i].offset+a+len>IWL8265_MODEL_SRAM_BYTES)return 0;
  *out=windows[i].offset+(size_t)a;return 1;
 }
 return 0;
}
void *iwl8265_model_sram_ptr(struct iwl8265_model*m,uint32_t addr,size_t len){
 size_t off=0;
 if(!m||!sram_offset(addr,len,&off))return 0;
 return m->sram+off;
}
static int decode_selector(uint32_t sel,uint32_t*addr){
 if((sel>>24)!=3u)return 0;
 const uint32_t low=sel&0xfffffu;
 if(low==0x0300cu)*addr=RELEASE_CPU;
 else if(low>=0x01d00u) *addr=0xa00000u|low; /* covers LMPM_CHICK and SCD */
 else if(low==0x01ff8u)*addr=LMPM_CHICK;
 else *addr=0xa00000u|low;
 return 1;
}
static void reset_config(struct iwl8265_model*m){
 memset(m->cfg,0,sizeof m->cfg);
 m->cfg[0]=0x24fd8086u; /* Intel 8265 */
 m->cfg[1]=(1u<<20)|P_MEM; /* capability list + memory decode */
 m->cfg[2]=0x02800078u;    /* network/other, rev 0x78 */
 m->cfg[4]=IWL8265_MODEL_BAR_BASE;
 m->cfg[0x34/4]=0x40;
 m->cfg[0x40/4]=(0x50u<<8)|1u; /* PM capability, D0 */
 m->cfg[0x44/4]=0;
 m->cfg[0x50/4]=(0x60u<<8)|5u; /* MSI capability, disabled */
 m->cfg[0x60/4]=0x11u;         /* MSI-X capability, disabled */
 m->cfg[0x70/4]=0x10u;         /* PCIe capability */
 m->cfg[0x78/4]=0;
 m->pci_command=(uint16_t)P_MEM;
 m->pci_initial=m->pci_command;
 m->pci_changes=m->bme_enables=m->pci_contained=0;
}
static void sw_reset_internal(struct iwl8265_model*m){
 memset(m->regs,0,sizeof m->regs);
 memset(m->prph,0,sizeof m->prph);
 memset(m->sram,0,sizeof m->sram);
 m->reset_count++;
 m->lmpm_chick=0;m->release_cpu=0;m->prph_sel_wr=m->prph_sel_rd=0;
 m->regs[CSR_REV/4]=0x235u;
 m->regs[CSR_GP/4]=GP_CLOCK|(m->rf_killed?0:GP_RF);
 m->regs[CSR_GP1/4]=m->rf_killed?2u:0u;
 m->regs[FH_WARM/4]=0x01f00000u;
 m->regs[FH_TX_ERROR/4]=m->tx_error;
 m->prph[(SCD_SRAM-0xa02c00u)/4]=IWL8265_MODEL_SCD_SRAM;
 m->rx_config=0;m->rx_status=RX_IDLE;m->rx_timer=0;
 m->rx_descriptor_reg=m->rx_status_reg=0;
 m->regs[RX_STATUS/4]=RX_IDLE;
 m->regs[CSR_MASK/4]=0;m->regs[CSR_INT/4]=0;m->regs[CSR_FH_INT/4]=0;
 m->uploads_pending=0;m->upload_count=0;m->alive_sent=0;
 m->upload_dest=m->upload_dma_low=m->upload_high_len=m->upload_descriptor=m->upload_length=0;
 m->upload_dest_set=0;
 m->upload_dma=0;m->upload_start_us=0;
 m->last_upload_dest=m->last_upload_length=0;m->last_upload_dma=0;
 m->rx_closed=0;m->rx_posted=0;m->rx_pages_written=0;m->rx_ring_checks=0;
 m->rx_config_creations=0;m->rx_stops=0;m->rx_pointer_writes=0;
 m->tx_count=0;m->command_count=0;m->command_replies=0;m->join_tx_count=0;
 m->last_command_kind=0;m->last_nvm_count=0;
 m->log_count=0;m->faults=0;m->guard_failures=0;m->irq_observations=0;
 m->bar_held=0;m->contained=0;m->epoch_valid=0;
}
static void log_write(struct iwl8265_model*m,uint32_t reg,uint32_t value){
 if(m->log_count<IWL8265_MODEL_MAX_LOG){
  m->log[m->log_count].reg=reg;m->log[m->log_count].value=value;m->log_count++;
 }
}
static int mac_lease(const struct iwl8265_model*m){
 return (m->regs[CSR_GP/4]&GP_REQUEST)!=0;
}
static int prph_value(const struct iwl8265_model*m,uint32_t addr,uint32_t*out){
 if(addr==RELEASE_CPU){*out=m->release_cpu;return 1;}
 if(addr==LMPM_CHICK){*out=m->lmpm_chick;return 1;}
 if(addr>=0xa02c00u&&addr<0xa03000u&&!(addr&3u)){
  *out=m->prph[(addr-0xa02c00u)/4];return 1;
 }
 return 0;
}
static int prph_write_value(struct iwl8265_model*m,uint32_t addr,uint32_t value){
 if(addr==RELEASE_CPU){
  m->release_cpu=(value==(1u<<24))?value:0;
  return value==(1u<<24);
 }
 if(addr==LMPM_CHICK){m->lmpm_chick=value;return 1;}
 if(addr>=0xa02c00u&&addr<0xa03000u&&!(addr&3u)){
  m->prph[(addr-0xa02c00u)/4]=value;return 1;
 }
 return 0;
}
void iwl8265_model_init(struct iwl8265_model*m){
 if(!m)return;
 memset(m,0,sizeof *m);
 m->allow_dma=1;
 m->auto_alive=1;
 m->service_latency_us=20;
 m->required_uploads=0;
 m->pci_initial=(uint16_t)P_MEM;
 reset_config(m);
 sw_reset_internal(m);
 m->log_count=0;m->reset_count=0;
}
void iwl8265_model_hard_reset(struct iwl8265_model*m){
 if(!m)return;
 reset_config(m);
 sw_reset_internal(m);
 m->log_count=0;
}
void iwl8265_model_sw_reset(struct iwl8265_model*m){
 if(m)sw_reset_internal(m);
}
void iwl8265_model_clear_log(struct iwl8265_model*m){if(m)m->log_count=0;}
void iwl8265_model_set_rf_kill(struct iwl8265_model*m,int killed){
 if(!m)return;
 m->rf_killed=killed?1u:0u;
 if(m->rf_killed){m->regs[CSR_GP/4]&=~GP_RF;m->regs[CSR_GP1/4]|=2u;}
 else{m->regs[CSR_GP/4]|=GP_RF;m->regs[CSR_GP1/4]&=~2u;}
}
void iwl8265_model_set_leftover_rx(struct iwl8265_model*m,int stuck_busy){
 if(!m)return;
 m->leftover_rx=1;m->stuck_rx_busy=stuck_busy?1u:0u;
 m->rx_config=RX_CONFIG_VALUE;m->rx_status=0;
 m->regs[RX_CONFIG/4]=RX_CONFIG_VALUE;m->regs[RX_STATUS/4]=0;
}
int iwl8265_model_irq_asserted(const struct iwl8265_model*m){
 return m&&(m->regs[CSR_INT/4]&m->regs[CSR_MASK/4])!=0;
}
static uint8_t *rx_window_host(struct iwl8265_model*m,struct iwl8265_model_dma**out){
 for(unsigned i=0;i<m->dma_count;i++)
  if(m->dma[i].kind==IWL8265_MODEL_DMA_RX){if(out)*out=&m->dma[i];return m->dma[i].host;}
 if(out)*out=0;
 return 0;
}
int iwl8265_model_map_dma(struct iwl8265_model*m,void*host,uint64_t bus,size_t bytes,
                          enum iwl8265_model_dma_kind kind){
 if(!m||!host||!bus||!bytes||((uintptr_t)host&4095u)||(bus&4095u)||
    bytes>(1ull<<36)||bus>(1ull<<36)-bytes||m->dma_count>=IWL8265_MODEL_MAX_DMA)return 0;
 for(unsigned i=0;i<m->dma_count;i++){
  const struct iwl8265_model_dma*w=&m->dma[i];
  if(bus<w->bus+w->bytes&&w->bus<bus+bytes)return 0;
  const uintptr_t h=(uintptr_t)host;
  if(h<(uintptr_t)w->host+w->bytes&&(uintptr_t)w->host<h+bytes)return 0;
 }
 m->dma[m->dma_count++]=(struct iwl8265_model_dma){host,bus,bytes,kind};
 return 1;
}
void *iwl8265_model_dma_ptr(const struct iwl8265_model*m,uint64_t bus,size_t bytes){
 if(!m||!bytes)return 0;
 for(unsigned i=0;i<m->dma_count;i++){
  const struct iwl8265_model_dma*w=&m->dma[i];
  if(bus>=w->bus&&bus-w->bus<=w->bytes&&bytes<=w->bytes-(size_t)(bus-w->bus))
   return (uint8_t*)w->host+(size_t)(bus-w->bus);
 }
 return 0;
}
int iwl8265_model_rx_ring_valid(struct iwl8265_model*m,unsigned posted){
 if(!m||!posted||posted>IWL_INIT_RX_PAGES||(posted%IWL_RX_POST)||
    ((posted+1ull)*IWL_RX_PAGE)>(1ull<<36)){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 struct iwl8265_model_dma*w=0;
 uint8_t*base=rx_window_host(m,&w);
 if(!base||!w||(posted+1ull)*IWL_RX_PAGE>w->bytes){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 for(unsigned slot=0;slot<IWL_RX_SLOTS;slot++){
  const uint32_t want=slot<posted?(uint32_t)((w->bus+(slot+1ull)*IWL_RX_PAGE)>>8):0;
  if(get32(base+slot*4)!=want){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 }
 m->rx_ring_checks++;
 return 1;
}
static int push_rx_frame(struct iwl8265_model*m,const void*source,size_t len){
 if(!m||!source||len<4||len>IWL_RX_PAGE-4){fault(m,IWL8265_MODEL_FAULT_RX_PAGE);return 0;}
 if(!(m->pci_command&P_MASTER)||
    (m->rx_config&RX_ENABLE)==0){fault(m,IWL8265_MODEL_FAULT_DMA_WITHOUT_BME);return 0;}
 struct iwl8265_model_dma*w=0;
 uint8_t*base=rx_window_host(m,&w);
 if(!base||!w||m->rx_closed>=m->rx_posted){fault(m,IWL8265_MODEL_FAULT_RX_PAGE);return 0;}
 const unsigned slot=m->rx_closed+1;
 if((slot+1ull)*IWL_RX_PAGE>w->bytes){fault(m,IWL8265_MODEL_FAULT_RX_PAGE);return 0;}
 uint8_t*page=base+(size_t)slot*IWL_RX_PAGE;
 memset(page,0,IWL_RX_PAGE);
 const size_t end=(4+len+63u)&~63u;
 if(end+4>IWL_RX_PAGE){fault(m,IWL8265_MODEL_FAULT_RX_PAGE);return 0;}
 put32(page,(uint32_t)len);
 memcpy(page+4,source,len);
 put32(page+end,0x55550000u);
 m->rx_closed++;
 put16(base+IWL_RX_STATUS,(unsigned)m->rx_closed);
 m->rx_pages_written++;
 return 1;
}
int iwl8265_model_push_mpdu(struct iwl8265_model*m,const void*mpdu,size_t len){
 return push_rx_frame(m,mpdu,len);
}
int iwl8265_model_send_alive(struct iwl8265_model*m,int radio_blocked){
 if(!m)return 0;
 uint8_t wire[68];
 memset(wire,0,sizeof wire);
 wire[0]=1;wire[3]=0x80;wire[4]=0xfe;wire[5]=0xca;
 wire[6]=radio_blocked?1:0;
 put32(wire+44,IWL8265_MODEL_SCD_SRAM);
 if(!push_rx_frame(m,wire,sizeof wire))return 0;
 m->alive_sent=1;
 return 1;
}
static int nvm_section(unsigned kind,const uint8_t**data,size_t*len){
 static const uint8_t kind1[4]={0x39,0x0e,0,0};
 static const uint8_t kind12[8]={0,0,0,0x33,3,0,0,0};
 static const uint8_t zeros[2048];
 switch(kind){
 case 1:*data=kind1;*len=4;return 1;
 case 3:*data=0;*len=2576;return 1;
 case 4:*data=zeros;*len=0;return 1;
 case 10:*data=zeros;*len=22;return 1;
 case 11:*data=zeros;*len=0;return 1;
 case 12:*data=kind12;*len=8;return 1;
 default:return 0;
 }
}
static int build_nvm_reply(struct iwl8265_model*m,const uint8_t*req,size_t req_len,uint8_t*resp,size_t cap,size_t*resp_len){
 if(req_len<12||cap<12)return 0;
 const unsigned kind=get16(req+6),offset=get16(req+8),requested=get16(req+10);
 const uint8_t*data=0;size_t total=0;
 if(!nvm_section(kind,&data,&total)){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
 const size_t remaining=offset<total?total-offset:0;
 const size_t count=remaining<requested?remaining:requested;
 if(12+count>cap)return 0;
 memset(resp,0,12+count);
 resp[0]=0x88;resp[1]=0;resp[2]=req[2];resp[3]=req[3];
 resp[4]=req[8];resp[5]=req[9];
 put16(resp+6,(unsigned)count);
 put16(resp+8,kind);
 put16(resp+10,count?0:1);
 if(count){
  if(kind==3){
   for(size_t i=0;i<count;i++){
    const size_t at=offset+i;
    resp[12+i]=(at==0||at==1)?1:(at==2574?1:0);
   }
  }else if(data){
   memcpy(resp+12,data+offset,count);
  }
 }
 m->last_command_kind=kind;m->last_nvm_count=(unsigned)count;
 *resp_len=12+count;return 1;
}
static int build_command_reply(struct iwl8265_model*m,const uint8_t*req,size_t req_len,uint8_t*resp,size_t cap,size_t*resp_len){
 if(req_len<4||cap<8)return 0;
 const unsigned op=req[0],group=req[1];
 if(op==0x88&&group==0)return build_nvm_reply(m,req,req_len,resp,cap,resp_len);
 unsigned payload=0;
 uint8_t body[220]={0};
 if(op==0xc8&&group==0&&req_len>=28){
  /* Survey world-domain read: 51 channels, all 20 MHz on 2.4 GHz. */
  payload=220;body[4]='Z';body[5]='Z';put32(body+12,51);
  for(unsigned i=0;i<51;i++)put16(body+16+4*i,0x0101);
 }else if(op==0x18||op==0x17){
  payload=4;body[0]=1;
  /* Join ADD_STA has group 0, length 52 and a zero tid_disable high byte;
     survey AUX shares opcode/group/length but has 0xffff at payload[2..3]. */
  if(op==0x18&&m->refuse_add_sta&&req_len==52&&req[7]==0)body[0]=0;
 }else if(op==0x1d&&req_len>=8){payload=4;body[2]=req[6];body[3]=req[7];}
 else if(op==0x28||op==0x08||group!=0){payload=0;}
 else{ /* generic empty legacy acknowledgement for other documented commands */
  payload=0;
 }
 if(4+payload>cap)return 0;
 resp[0]=(uint8_t)op;resp[1]=(uint8_t)group;resp[2]=req[2];resp[3]=req[3];
 if(payload)memcpy(resp+4,body,payload);
 *resp_len=4+payload;return 1;
}
static struct iwl8265_model_tx *record_tx(struct iwl8265_model*m,unsigned q,unsigned slot,
 uint32_t kick,uint64_t ring_bus,uint64_t tfd_bus,uint64_t data_bus,
 const uint8_t*data,size_t len){
 if(m->tx_count>=IWL8265_MODEL_MAX_TX)return 0;
 struct iwl8265_model_tx*r=&m->tx[m->tx_count++];
 memset(r,0,sizeof *r);
 r->queue=q;r->slot=slot;r->kick=kick;r->ring_bus=ring_bus;r->tfd_bus=tfd_bus;
 r->data_bus=data_bus;r->length=(unsigned)len;
 const size_t copy=len<sizeof r->data?len:sizeof r->data;
 if(data&&copy)memcpy(r->data,data,copy);
 return r;
}
static int tx_kick(struct iwl8265_model*m,uint32_t kick){
 if(!(m->pci_command&P_MASTER)){fault(m,IWL8265_MODEL_FAULT_DMA_WITHOUT_BME);return 0;}
 if(m->corrupt_tx_descriptor){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 unsigned q,slot;
 if(kick<=IWL_CMD_LIMIT){q=0;slot=kick-1;}
 else{
  q=kick>>8;slot=kick&0xffu;
  if((q!=4&&q!=5)||slot>=IWL_JOIN_SLOTS){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
 }
 if(m->prph[(SCD_FACT-0xa02c00u)/4]!=SCD_FIFO||
    m->prph[(SCD_ENABLE-0xa02c00u)/4]!=1||
    m->regs[TX_DMA7/4]!=TX_ON){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
 if(q!=0){
  const unsigned dma_reg=q==5?TX_DMA3:TX_DMA1;
  if(m->regs[dma_reg/4]!=TX_ON){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
 }
 const uint32_t base_reg=q==0?TX_BASE0:(q==5?TX_BASE5:TX_BASE4);
 const uint64_t ring_bus=(uint64_t)m->regs[base_reg/4]<<8;
 const uint64_t tfd_bus=ring_bus+(uint64_t)slot*IWL_CMD_TFD_BYTES;
 if(!ring_bus){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 const uint8_t*tfd=iwl8265_model_dma_ptr(m,tfd_bus,IWL_CMD_TFD_BYTES);
 if(!tfd){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 if(tfd[0]||tfd[1]||tfd[2]||tfd[3]!=1){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 for(unsigned i=10;i<IWL_CMD_TFD_BYTES;i++)if(tfd[i]){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 const uint64_t data_bus=(uint64_t)get32(tfd+4)|((uint64_t)(tfd[8]&0x0fu)<<32);
 const unsigned len=((tfd[8]>>4)&0x0fu)|((unsigned)tfd[9]<<4);
 if(!len){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 if(q==0){
  if(len>IWL_CMD_RT_STRIDE||data_bus<ring_bus+IWL_CMD_RING_BYTES){
   fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;
  }
 }else{
  const uint64_t frames_floor=ring_bus+(q==4?IWL_JOIN_RING_TOTAL:IWL_JOIN_RING_BYTES);
  if(data_bus<frames_floor||len>56u+IWL_JOIN_TX_MAX){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 }
 const uint8_t*data=iwl8265_model_dma_ptr(m,data_bus,len);
 if(!data){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
 if(!record_tx(m,q,slot,kick,ring_bus,tfd_bus,data_bus,data,len)){
  fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;
 }
 if(q==0){
  m->prph[(SCD_WR0-0xa02c00u)/4]=kick;
  m->prph[(SCD_RD0-0xa02c00u)/4]=kick;
  m->command_count++;
  if(m->drop_reply)return 1;
  uint8_t reply[12+4096];
  size_t reply_len=0;
  if(!build_command_reply(m,data,len,reply,sizeof reply,&reply_len)||
     !push_rx_frame(m,reply,reply_len))return 0;
  m->command_replies++;
  return 1;
 }
 const uint32_t wr=q==5?SCD_WR5:SCD_WR4,rd=q==5?SCD_RD5:SCD_RD4;
 m->prph[(wr-0xa02c00u)/4]=slot+1;
 m->prph[(rd-0xa02c00u)/4]=slot+1;
 m->join_tx_count++;
 return 1;
}
void iwl8265_model_tick(struct iwl8265_model*m,unsigned us){
 if(!m)return;
 m->time_us+=us;
 if(m->uploads_pending&&!m->uploads_stalled&&
    m->time_us-m->upload_start_us>=m->service_latency_us){
  const uint8_t*source=iwl8265_model_dma_ptr(m,m->upload_dma,m->upload_length);
  size_t off=0;
  if(!source||!sram_offset(m->upload_dest,m->upload_length,&off)){
   fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);
  }else{
   memcpy(m->sram+off,source,m->upload_length);
   m->upload_count++;
   m->last_upload_dest=m->upload_dest;
   m->last_upload_length=m->upload_length;
   m->last_upload_dma=m->upload_dma;
   m->regs[CSR_INT/4]|=INT_TX;
   m->regs[CSR_FH_INT/4]|=FH_TX;
   m->irq_observations++;
  }
  m->uploads_pending=0;
 }
 if(m->auto_alive&&!m->alive_sent&&!m->uploads_pending&&
    m->release_cpu==(1u<<24)&&
    (!m->require_uploads||m->upload_count>=m->required_uploads)&&
    (m->rx_config&RX_ENABLE)&&m->rx_posted>m->rx_closed){
  if(iwl8265_model_send_alive(m,m->alive_radio_blocked?1:0))m->alive_sent=1;
 }
}
uint32_t iwl8265_model_cfg_read(void*ctx,uint8_t bus,uint8_t slot,uint8_t func,uint8_t reg){
 struct iwl8265_model*m=ctx;
 if(!m||bus!=IWL8265_MODEL_PCI_BUS||slot!=IWL8265_MODEL_PCI_SLOT||
    func!=IWL8265_MODEL_PCI_FUNC)return UINT32_MAX;
 return m->cfg[(reg&0xfcu)/4];
}
int iwl8265_model_command(void*ctx,uint16_t*out){
 struct iwl8265_model*m=ctx;
 if(!m||!out)return 0;
 *out=m->pci_command;return 1;
}
int iwl8265_model_pci_change(struct iwl8265_model*m,uint16_t from,uint16_t to){
 if(!m||from!=m->pci_command)return 0;
 if((from^to)&~0x0406u)return 0;
 if(to&1u)return 0; /* Never enable I/O decoding. */
 if(to&P_MASTER){
  if((to&(P_MEM|P_INTX_OFF))!=(P_MEM|P_INTX_OFF))return 0;
  if(!(from&P_MASTER)&&!m->allow_dma)return 0;
 }
 m->pci_command=to;
 m->cfg[1]=(m->cfg[1]&0xffff0000u)|to;
 m->pci_changes++;
 if((to&P_MASTER)&&!(from&P_MASTER))m->bme_enables++;
 return 1;
}
int iwl8265_model_change(void*ctx,uint16_t from,uint16_t to){
 return iwl8265_model_pci_change(ctx,from,to);
}
int iwl8265_model_dma_policy(void*ctx){
 const struct iwl8265_model*m=ctx;
 return m&&m->allow_dma?1:0;
}
int iwl8265_model_pci_contain(struct iwl8265_model*m,uint16_t own,uint16_t off){
 if(!m||(own^off)!=P_MASTER||(off&P_MASTER))return 0;
 const uint16_t live=m->pci_command;
 if(live!=own&&live!=off)return 0;
 m->pci_command=off;
 m->cfg[1]=(m->cfg[1]&0xffff0000u)|off;
 m->pci_contained++;
 return 1;
}
int iwl8265_model_contain(void*ctx,uint16_t own,uint16_t off){
 return iwl8265_model_pci_contain(ctx,own,off);
}
int iwl8265_model_prph_get(const struct iwl8265_model*m,uint32_t addr,uint32_t*out){
 return m&&out&&prph_value(m,addr,out);
}
int iwl8265_model_mmio_read(struct iwl8265_model*m,uint32_t reg,uint32_t*out){
 if(!m||!out||(reg&3u)||reg>=IWL8265_MODEL_BAR_BYTES)return 0;
 if(reg>=0x400u&&!mac_lease(m)){m->guard_failures++;return 0;}
 switch(reg){
 case CSR_GP: *out=m->regs[reg/4]|(m->rf_killed?0:GP_RF);return 1;
 case CSR_REV: *out=0x235u;return 1;
 case RX_STATUS: *out=m->rx_status;return 1;
 case RX_CONFIG: *out=m->rx_config;return 1;
 case RX_DESC: *out=m->rx_descriptor_reg;return 1;
 case RX_STATUS_WR: *out=m->rx_status_reg;return 1;
 case RX_POST: *out=m->regs[RX_POST/4];return 1;
 case PH_DR: {
  uint32_t addr=0,val=0;
  if(!decode_selector(m->prph_sel_rd,&addr)||!prph_value(m,addr,&val))
   {m->guard_failures++;return 0;}
  *out=val;return 1;
 }
 case 0x41c: {
  const uint32_t addr=m->regs[0x40c/4];size_t off=0;
  if(!sram_offset(addr,4,&off)){m->guard_failures++;return 0;}
  *out=get32(m->sram+off);return 1;
 }
 case FH_TX_ERROR: *out=m->tx_error;return 1;
 case TX_IDLE: {
  uint32_t idle=0;
  if(!m->stall_tx_idle&&m->regs[TX_DMA7/4]==0)idle|=TX_IDLE_7;
  if(m->regs[TX_DMA1/4]==0)idle|=TX_IDLE_1;
  if(m->regs[TX_DMA3/4]==0)idle|=TX_IDLE_3;
  *out=idle;return 1;
 }
 default: *out=m->regs[reg/4];return 1;
 }
}
static int tx_dma_reg(uint32_t reg){
 return reg>=TX_DMA0&&reg<=TX_DMA0+7u*0x20u&&!((reg-TX_DMA0)&0x1fu);
}
int iwl8265_model_mmio_write(struct iwl8265_model*m,uint32_t reg,uint32_t value){
 if(!m||(reg&3u)||reg>=IWL8265_MODEL_BAR_BYTES)return 0;
 if(reg>=0x400u&&!mac_lease(m)){m->guard_failures++;return 0;}
 log_write(m,reg,value);
 if(reg==CSR_INT||reg==CSR_FH_INT){
  m->regs[reg/4]&=~value;return 1;
 }
 if(reg==CSR_MASK){m->regs[reg/4]=value;return 1;}
 if(reg==CSR_RESET){
  if(value&0x80u){sw_reset_internal(m);return 1;}
  m->regs[reg/4]=value;
  if(value&0x200u){
   if(!m->stall_stop_master)m->regs[reg/4]|=0x100u;
   else fault(m,IWL8265_MODEL_FAULT_STUCK);
  }
  return 1;
 }
 if(reg==CSR_IFACE||reg==CSR_GIO||reg==CSR_MBOX||reg==CSR_CHICKEN||
    reg==CSR_HPET||reg==FH_WARM||reg==FH_LOAD_STATUS){
  m->regs[reg/4]=value;return 1;
 }
 if(reg==CSR_GP){m->regs[reg/4]=value|(m->rf_killed?0:GP_RF);return 1;}
 if(reg==CSR_GP1_CLR){
  m->regs[CSR_GP1/4]&=~(value&6u);return 1;
 }
 if(reg==PH_W){if((value>>24)!=3u){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
  m->prph_sel_wr=value;return 1;}
 if(reg==PH_R){if((value>>24)!=3u){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
  m->prph_sel_rd=value;return 1;}
 if(reg==PH_DW){
  uint32_t addr=0;
  if(!decode_selector(m->prph_sel_wr,&addr)||!prph_write_value(m,addr,value)){
   fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;
  }
  m->regs[reg/4]=value;return 1;
 }
 if(reg==0x40c||reg==0x410){
  size_t off=0;
  if(!sram_offset(value,4,&off)){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
  m->regs[reg/4]=value;return 1;
 }
 if(reg==0x418){
  const uint32_t addr=m->regs[0x410/4];size_t off=0;
  if(!sram_offset(addr,4,&off)){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
  put32(m->sram+off,value);return 1;
 }
 if(reg==RX_CONFIG){
  if(value){
   if(!(m->pci_command&P_MASTER)){fault(m,IWL8265_MODEL_FAULT_DMA_WITHOUT_BME);return 0;}
   if((value&RX_ENABLE)!=(RX_ACTIVE)||!(value&(1u<<12))){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
   m->rx_config=value;m->rx_status=0;m->rx_config_creations++;
   m->regs[RX_CONFIG/4]=value;m->regs[RX_STATUS/4]=0;
  }else{
   m->rx_config=0;m->regs[RX_CONFIG/4]=0;m->rx_stops++;
   if(!m->stuck_rx_busy){m->rx_status=RX_IDLE;m->regs[RX_STATUS/4]=RX_IDLE;}
  }
  return 1;
 }
 if(reg==RX_STATUS){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
 if(reg==RX_DESC||reg==RX_STATUS_WR||reg==RX_POST||reg==RX_READ||
    reg==RX_PRIVATE_POST||reg==RX_FLUSH){
  const int enabled=(m->rx_config&RX_ENABLE)!=0;
  const int idle=(m->rx_status&RX_IDLE)!=0;
  if(reg==RX_POST&&value){
   if(!enabled||!(m->pci_command&P_MASTER)){fault(m,IWL8265_MODEL_FAULT_RX_POINTER_ORDER);return 0;}
   if((value%IWL_RX_POST)||value>IWL_INIT_RX_PAGES||value<m->rx_posted||
      !m->rx_descriptor_reg||!m->rx_status_reg){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
   if(!iwl8265_model_rx_ring_valid(m,value))return 0;
   m->rx_posted=value;m->regs[RX_POST/4]=value;m->rx_pointer_writes++;return 1;
  }
  if(enabled||!idle){fault(m,IWL8265_MODEL_FAULT_RX_POINTER_ORDER);return 0;}
  if(reg==RX_POST&&value){fault(m,IWL8265_MODEL_FAULT_RX_POINTER_ORDER);return 0;}
  struct iwl8265_model_dma*w=0;
  (void)rx_window_host(m,&w);
  if(reg==RX_DESC){
   if(value&&w&&value!=(uint32_t)(w->bus>>8)){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
   m->rx_descriptor_reg=value;m->regs[RX_DESC/4]=value;
  }else if(reg==RX_STATUS_WR){
   if(value&&w&&value!=(uint32_t)((w->bus+IWL_RX_STATUS)>>4)){fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;}
   m->rx_status_reg=value;m->regs[RX_STATUS_WR/4]=value;
  }else{
   if(value){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
   m->regs[reg/4]=0;
  }
  m->rx_pointer_writes++;
  return 1;
 }
 if(reg==FH_DESC_DEST){m->upload_dest=value;m->upload_dest_set=1;m->regs[reg/4]=value;return 1;}
 if(reg==FH_DESC_DMA){m->upload_dma_low=value;m->regs[reg/4]=value;return 1;}
 if(reg==FH_DESC_LEN){
  m->upload_high_len=value;m->regs[reg/4]=value;
  m->upload_dma=(uint64_t)m->upload_dma_low|((uint64_t)(value>>28)<<32);
  m->upload_length=value&0x0fffffffu;
  return 1;
 }
 if(reg==FH_DESC_CTL){m->upload_descriptor=value;m->regs[reg/4]=value;return 1;}
 if(reg==FH_SERVICE){
  if(value==0){
   m->uploads_pending=0;m->upload_dest_set=0;m->regs[reg/4]=0;return 1;
  }
  if(value==SERVICE_ARM){
   if(value!=SERVICE_ARM||m->upload_descriptor!=UPLOAD_CTL||
      !m->upload_dest_set||!m->upload_length||m->upload_length>IWL8265_CHUNK_MAX){
    fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;
   }
   size_t off=0;
   if(!sram_offset(m->upload_dest,m->upload_length,&off)||
      !iwl8265_model_dma_ptr(m,m->upload_dma,m->upload_length)){
    fault(m,IWL8265_MODEL_FAULT_BAD_DESCRIPTOR);return 0;
   }
   m->uploads_pending=1;m->upload_start_us=m->time_us;
   m->regs[reg/4]=value;return 1;
  }
  m->regs[reg/4]=value;return 1;
 }
 if(reg==TX_BASE0||reg==TX_BASE4||reg==TX_BASE5){
  m->regs[reg/4]=value;return 1;
 }
 if(tx_dma_reg(reg)){
  if(value&&value!=TX_ON){fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;}
  m->regs[reg/4]=value;return 1;
 }
 if(reg==TX_KICK){
  if(value==0){m->regs[reg/4]=0;m->prph[(SCD_WR0-0xa02c00u)/4]=0;return 1;}
  if(!tx_kick(m,value))return 0;
  m->regs[reg/4]=value;return 1;
 }
 fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);
 return 0;
}
int iwl8265_model_mmio_write8(struct iwl8265_model*m,uint32_t reg,uint8_t value){
 if(!m||reg!=4||!mac_lease(m)||!(m->rx_config&RX_ENABLE)){
  fault(m,IWL8265_MODEL_FAULT_BAD_REGISTER);return 0;
 }
 m->regs[reg/4]=(m->regs[reg/4]&~0xffu)|value;
 m->rx_timer=value;
 return 1;
}
int iwl8265_model_rx_read(void*ctx,uint32_t reg,uint32_t*out){
 return iwl8265_model_mmio_read(ctx,reg,out);
}
int iwl8265_model_rx_write(void*ctx,uint32_t reg,uint32_t value){
 return iwl8265_model_mmio_write(ctx,reg,value);
}
int iwl8265_model_rx_wait(void*ctx,unsigned us){
 struct iwl8265_model*m=ctx;
 if(!m||!us)return 0;
 iwl8265_model_tick(m,us);
 return 1;
}
int iwl8265_model_rx_publish(void*ctx){
 struct iwl8265_model*m=ctx;
 if(!m||!(m->pci_command&P_MASTER)||!m->rx_descriptor_reg||!m->rx_status_reg){
  fault(m,IWL8265_MODEL_FAULT_DMA_WITHOUT_BME);return 0;
 }
 struct iwl8265_model_dma*w=0;
 if(!rx_window_host(m,&w)){fault(m,IWL8265_MODEL_FAULT_RX_PAGE);return 0;}
 return 1;
}
void iwl8265_model_rx_io(struct iwl8265_model*m,struct iwl8265_rx_io*io){
 if(!m||!io)return;
 *io=(struct iwl8265_rx_io){m,IWL8265_MODEL_BAR_BYTES,iwl8265_model_rx_read,
  iwl8265_model_rx_write,iwl8265_model_rx_wait,iwl8265_model_rx_publish};
}
static int bar_guard(void*ctx,uint64_t epoch){
 struct iwl8265_model*m=ctx;
 if(!m)return 0;
 if(!m->epoch_valid||epoch!=m->epoch||!m->link||m->contained){
  m->guard_failures++;return 0;
 }
 const struct iwl8265_link*l=m->link;
 if(l->stopped||!l->settled||!l->armed||m->pci_command!=l->dma){
  m->guard_failures++;return 0;
 }
 const uint32_t iface=m->regs[CSR_IFACE/4],gp=m->regs[CSR_GP/4];
 if((iface&(IFACE_READY|IFACE_WRONG))!=IFACE_READY||!(gp&GP_RF)){
  m->guard_failures++;return 0;
 }
 if(l->held){
  if((gp&(GP_REQUEST|GP_CLOCK|GP_ASLEEP))!=(GP_REQUEST|GP_CLOCK)){
   m->guard_failures++;return 0;
  }
 }else if(gp&GP_REQUEST){
  m->guard_failures++;return 0;
 }
 return 1;
}
static int bar_hold(void*ctx,uint64_t epoch){
 struct iwl8265_model*m=ctx;
 if(!m||m->bar_held||!bar_guard(m,epoch))return 0;
 if(!m->link||!iwl8265_link_enter(m->link))return 0;
 if(!bar_guard(m,epoch)){
  (void)iwl8265_link_leave(m->link);return 0;
 }
 m->bar_held=1;return 1;
}
static int bar_release(void*ctx){
 struct iwl8265_model*m=ctx;
 if(!m||!m->bar_held)return 0;
 if(!bar_guard(m,m->epoch))return 0;
 m->bar_held=0;
 return iwl8265_link_leave(m->link);
}
static int bar_read32(void*ctx,uint32_t reg,uint32_t*out){
 struct iwl8265_model*m=ctx;
 if(!m||!m->bar_held||!bar_guard(m,m->epoch))return 0;
 return iwl8265_model_mmio_read(m,reg,out);
}
static int bar_write32(void*ctx,uint32_t reg,uint32_t value){
 struct iwl8265_model*m=ctx;
 if(!m||!m->bar_held||!bar_guard(m,m->epoch))return 0;
 return iwl8265_model_mmio_write(m,reg,value);
}
static int bar_sync(void*ctx,enum iwl_cmd_sync way){
 struct iwl8265_model*m=ctx;
 if(!m||!m->epoch_valid||!bar_guard(m,m->epoch))return 0;
 if(way==IWL_CMD_TO_DEVICE)return m->bar_held&&m->link&&m->link->held;
 if(way==IWL_CMD_FROM_DEVICE)return !m->bar_held&&m->link&&!m->link->held;
 return 0;
}
static int bar_delay(void*ctx,unsigned us){
 struct iwl8265_model*m=ctx;
 if(!m||us!=10||!m->bar_held||!bar_guard(m,m->epoch))return 0;
 iwl8265_model_tick(m,us);return 1;
}
static int bar_contain(void*ctx,uint64_t epoch){
 struct iwl8265_model*m=ctx;
 if(!m||!m->epoch_valid||epoch!=m->epoch||!m->link)return 0;
 m->epoch_valid=0;m->bar_held=0;m->contained=1;
 return iwl8265_link_emergency(m->link)?1:0;
}
void iwl8265_model_cmd_bar(struct iwl8265_model*m,struct iwl8265_cmd_bar*bar){
 if(!m||!bar)return;
 *bar=(struct iwl8265_cmd_bar){m,bar_guard,bar_hold,bar_release,bar_read32,
  bar_write32,bar_sync,bar_delay,bar_contain};
}
