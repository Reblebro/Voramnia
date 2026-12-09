#include "iwl8265_calibration.h"
enum { ANT_CMD=0x98, PHY_CFG=0x6a, PHY_NOTE=0x6b, PHY_DB=0x6c, INIT_COMPLETE=4,
       CFG=1,NCH=2,PAPD=4,TXP=5,PAPD_FIRST=2,TXP_FIRST=2+IWL_CAL_PAPD_GROUPS };
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){w16(p,v);w16(p+2,v>>16);}
void iwl8265_cal_discard(struct iwl8265_calibration*c){
 if(c){
  volatile uint8_t*p=(volatile uint8_t*)c;
  for(size_t i=0;i<sizeof(*c);i++)p[i]=0;
 }
}
int iwl8265_cal_init(struct iwl8265_calibration*c,const struct iwl8265_fw_profile*f,
 const struct iwl8265_scan_board*b,uint64_t adapter,uint64_t epoch,unsigned flags){
 if(!c)return 0;
 iwl8265_cal_discard(c);
 if(!f||!b||!adapter||!epoch||flags!=IWL_CAL_INIT_OK||!b->rx20||
    f->phy_cfg_abi!=1||f->tx_ant_abi!=1||!f->init_cal.flow||!f->runtime_cal.flow||
    (b->rx20&~IWL_SCAN_CHANNEL_MASK)||!b->tx_ant||!b->rx_ant||
    ((b->tx_ant|b->rx_ant)&~15u))return 0;
 const uint32_t tx=((f->phy_sku>>16)&15u)&b->tx_ant;
 const uint32_t rx=((f->phy_sku>>20)&15u)&b->rx_ant;
 if(!tx||!rx)return 0;
 c->adapter=adapter;c->epoch=epoch;c->tx_ant=tx;c->board_channels=b->rx20;
 c->phy=(f->phy_sku&~(0xffu<<16))|(tx<<16)|(rx<<20);
 c->init=f->init_cal;c->runtime=f->runtime_cal;c->phase=IWL_CAL_INIT_ANT;
 return 1;
}
static int consistent(const struct iwl8265_calibration*c,const struct iwl_cal_record*r){
 return r->len&&r->len<=IWL_CAL_MAX_RECORD&&c->used<=IWL_CAL_STORE&&
        r->offset<=c->used&&r->len<=c->used-r->offset;
}
static int config_set(const struct iwl8265_calibration*c){
 if(!consistent(c,c->record)||!consistent(c,c->record+1)||!c->papd||!c->txp||
    c->papd>IWL_CAL_PAPD_GROUPS||c->txp>IWL_CAL_TXP_GROUPS)return 0;
 for(unsigned i=0;i<c->papd;i++)if(!consistent(c,c->record+PAPD_FIRST+i))return 0;
 for(unsigned i=0;i<c->txp;i++)if(!consistent(c,c->record+TXP_FIRST+i))return 0;
 return 1;
}
int iwl8265_cal_next(struct iwl8265_calibration*c,struct iwl_cal_command*out){
 if(!c||!out||c->pending)return 0;
 switch(c->phase){
 case IWL_CAL_INIT_ANT:case IWL_CAL_RT_ANT:
  out->opcode=ANT_CMD;out->bytes=4;w32(out->payload,c->tx_ant);break;
 case IWL_CAL_INIT_PHY:case IWL_CAL_RT_PHY: {
  const struct iwl8265_calibration_trigger*t=c->phase==IWL_CAL_INIT_PHY?&c->init:&c->runtime;
  out->opcode=PHY_CFG;out->bytes=12;w32(out->payload,c->phy);
  w32(out->payload+4,t->flow);w32(out->payload+8,t->event);
  if(c->phase==IWL_CAL_INIT_PHY)c->phase=IWL_CAL_COLLECT;
  break;
 }
 case IWL_CAL_REPLAY: {
  while(c->cursor<IWL_CAL_RECORDS&&!c->record[c->cursor].len)c->cursor++;
  if(c->cursor==IWL_CAL_RECORDS){c->phase=IWL_CAL_RT_PHY;return iwl8265_cal_next(c,out);}
  const struct iwl_cal_record*r=c->record+c->cursor;
  if(!consistent(c,r)){iwl8265_cal_discard(c);return 0;}
  out->opcode=PHY_DB;out->bytes=r->len+4;
  w16(out->payload,r->type);w16(out->payload+2,r->len);
  for(unsigned i=0;i<r->len;i++)out->payload[4+i]=c->data[r->offset+i];
  break;
 }
 default:return 0;
 }
 out->ticket=++c->ticket;c->pending=1;
 return 1;
}
int iwl8265_cal_ack(struct iwl8265_calibration*c,uint64_t epoch,uint32_t ticket,int accepted){
 if(!c||c->epoch!=epoch||!c->pending||c->ticket!=ticket)return 0;
 if(accepted!=1){iwl8265_cal_discard(c);return 0;}
 c->pending=0;
 switch(c->phase){
 case IWL_CAL_INIT_ANT:c->phase=IWL_CAL_INIT_PHY;break;
 case IWL_CAL_COLLECT:c->phy_ok=1;if(c->init_done)c->phase=IWL_CAL_SEALED;break;
 case IWL_CAL_RT_ANT:c->phase=IWL_CAL_REPLAY;break;
 case IWL_CAL_REPLAY:c->cursor++;break;
 case IWL_CAL_RT_PHY:c->phase=IWL_CAL_READY;break;
 default:iwl8265_cal_discard(c);return 0;
 }
 return 1;
}
int iwl8265_cal_note(struct iwl8265_calibration*c,uint64_t epoch,unsigned opcode,const void*bytes,size_t n){
 if(!c||epoch!=c->epoch||c->phase!=IWL_CAL_COLLECT||c->init_done)return 0;
 if(opcode==INIT_COMPLETE){
  if(n||!config_set(c))goto failed;
  c->init_done=1;
  if(c->phy_ok)c->phase=IWL_CAL_SEALED;
  return 1;
 }
 if(opcode!=PHY_NOTE)return 0;
 if(!bytes||n<4)goto failed;
 const uint8_t*p=bytes;
 const unsigned type=le16(p),len=le16(p+2);
 if(!len||len>IWL_CAL_MAX_RECORD||n!=4+len)goto failed;
 unsigned slot=0;
 switch(type){
 case CFG:slot=0;break;
 case NCH:slot=1;break;
 case PAPD:case TXP: {
  if(len<(type==PAPD?2u:6u))goto failed;
  const unsigned group=le16(p+4);
  unsigned*count=type==PAPD?&c->papd:&c->txp;
  if(group>=(type==PAPD?IWL_CAL_PAPD_GROUPS:IWL_CAL_TXP_GROUPS))goto failed;
  if(!*count)*count=group+1; /* Intel firmware reports largest group first. */
  if(group>=*count)goto failed;
  slot=(type==PAPD?PAPD_FIRST:TXP_FIRST)+group;
  break;
 }
 default:goto failed;
 }
 struct iwl_cal_record*r=c->record+slot;
 if(r->len){
  if(r->len!=len||r->type!=type||!consistent(c,r))goto failed;
  for(unsigned i=0;i<len;i++)if(c->data[r->offset+i]!=p[4+i])goto failed;
  return 1; /* Identical replay is harmless; conflicting values are not. */
 }
 if(c->used>IWL_CAL_STORE||len>IWL_CAL_STORE-c->used)goto failed;
 *r=(struct iwl_cal_record){(uint16_t)type,(uint16_t)len,(uint16_t)c->used};
 for(unsigned i=0;i<len;i++)c->data[c->used+i]=p[4+i];
 c->used+=len;
 return 1;
failed:
 iwl8265_cal_discard(c);return -1;
}
#ifndef VORAMNIA_8265_CAL_INIT_ONLY
int iwl8265_cal_runtime(struct iwl8265_calibration*c,const struct iwl8265_pager*p,
 uint64_t adapter,uint64_t epoch,unsigned flags){
 if(!c||c->phase!=IWL_CAL_SEALED||c->pending||adapter!=c->adapter||epoch<=c->epoch||
    flags!=IWL_CAL_RUNTIME_OK||!iwl8265_paging_ready(p,adapter,epoch)||!config_set(c))return 0;
 c->epoch=epoch;c->phase=IWL_CAL_RT_ANT;c->cursor=0;
 return 1;
}

#ifndef VORAMNIA_8265_RUNTIME_ONLY
int iwl8265_cal_scan(const struct iwl8265_calibration*c,uint64_t adapter,uint64_t epoch,
 const struct iwl8265_fw_profile*f,const struct iwl8265_scan_board*b,unsigned flags,
 uint64_t firmware,uint64_t platform,uint32_t uid,unsigned mac,struct iwl8265_scan_request*out){
 if(!c||!b||c->phase!=IWL_CAL_READY||c->adapter!=adapter||c->epoch!=epoch||
    c->board_channels!=b->rx20||flags!=(IWL_SCAN_READY&~IWL_SCAN_CALIBRATED)){
  if(out)*out=(struct iwl8265_scan_request){0};
  return 0;
 }
 return iwl8265_scan_build(f,b,flags|IWL_SCAN_CALIBRATED,firmware,platform,uid,mac,out);
}

#endif

#endif
