#include "iwl8265_cmd_bus.h"

static int bus_guard(void*ctx,uint64_t epoch){
 const struct iwl8265_cmd_bus*b=ctx;
 return !b->ended&&b->epoch==epoch&&b->bar->guard(b->bar->ctx,epoch)==1;
}
static int rd(const struct iwl8265_cmd_bus*b,uint32_t a,uint32_t*v){
 return b->held&&bus_guard((void*)b,b->epoch)&&b->bar->read32(b->bar->ctx,a,v)==1&&*v!=UINT32_MAX;
}
static int wr(const struct iwl8265_cmd_bus*b,uint32_t a,uint32_t v){
 return b->held&&bus_guard((void*)b,b->epoch)&&b->bar->write32(b->bar->ctx,a,v)==1;
}
static int bus_hold(void*ctx,uint64_t epoch){
 struct iwl8265_cmd_bus*b=ctx;
 if(b->held||!bus_guard(b,epoch)||b->bar->hold(b->bar->ctx,epoch)!=1)return 0;
 b->held=1;return 1;
}
static int bus_release(void*ctx){
 struct iwl8265_cmd_bus*b=ctx;
 if(!b->held||!bus_guard(b,b->epoch)||b->bar->release(b->bar->ctx)!=1)return 0;
 b->held=0;return 1;
}
static int bus_sync(void*ctx,enum iwl_cmd_sync way){
 struct iwl8265_cmd_bus*b=ctx;
 return (way==IWL_CMD_TO_DEVICE||way==IWL_CMD_FROM_DEVICE)&&bus_guard(b,b->epoch)&&
        b->bar->sync(b->bar->ctx,way)==1;
}
static int bus_delay(void*ctx,unsigned us){
 struct iwl8265_cmd_bus*b=ctx;
 return b->held&&us==10&&bus_guard(b,b->epoch)&&b->bar->delay(b->bar->ctx,us)==1;
}
static int bus_contain(void*ctx,uint64_t epoch){
 struct iwl8265_cmd_bus*b=ctx;
 if(b->ended||epoch!=b->epoch)return 0;
 b->ended=1;b->held=0;
 return b->bar->contain(b->bar->ctx,epoch)==1;
}
static int read_mmio(uint32_t a){
 return a==0x19d0||a==0x19e0||a==0x19e4||a==0x1bc8||a==0x1eb0||
        (a>=0x1d00&&a<=0x1de0&&!(a&31u));
}
static int read_prph(uint32_t a){
 switch(a){
 case 0xa02c00:case 0xa02c08:case 0xa02c10:case 0xa02c14:case 0xa02c18:case 0xa02c68:
 case 0xa02c28:case 0xa02c2c:case 0xa02c78:case 0xa02c7c:
 case 0xa02ce8:case 0xa02d0c:case 0xa02da8:case 0xa02e44:case 0xa02e48:case 0xa02e54:return 1;
 default:return 0;
 }
}
static uint32_t selector(uint32_t a){return 0x03000000u|(a&0x000fffffu);}
int iwl8265_cmd_bar_read_scheduler(const struct iwl8265_cmd_bar*b,uint64_t epoch,uint32_t*out){
 if(!b||!epoch||!out||!b->guard||!b->hold||!b->release||!b->read32||!b->write32)return 0;
 *out=0;
 if(b->guard(b->ctx,epoch)!=1||b->hold(b->ctx,epoch)!=1)return -1;
 uint32_t v=0;
 const int read=b->guard(b->ctx,epoch)==1&&
  b->write32(b->ctx,0x448,selector(0xa02c00))==1&&
  b->guard(b->ctx,epoch)==1&&b->read32(b->ctx,0x450,&v)==1;
 if(b->guard(b->ctx,epoch)!=1||b->release(b->ctx)!=1||b->guard(b->ctx,epoch)!=1)return -1;
 if(!read||!v||v==UINT32_MAX)return 0;
 *out=v;return 1;
}
static int bus_read(void*ctx,enum iwl_cmd_space type,uint32_t a,uint32_t*v){
 const struct iwl8265_cmd_bus*b=ctx;
 if(!v)return 0;
 switch(type){
 case IWL_CMD_MMIO:return read_mmio(a)&&rd(b,a,v);
 case IWL_CMD_PRPH:return read_prph(a)&&wr(b,0x448,selector(a))&&rd(b,0x450,v);
 case IWL_CMD_SRAM:return (a==b->sram+0x600u||a==b->sram+0x604u)&&wr(b,0x40c,a)&&rd(b,0x41c,v);
 }
 return 0;
}
static int can_write_prph(struct iwl8265_cmd_bus*b,uint32_t a,uint32_t v){
 uint32_t now=0;
 switch(a){
 case 0xa02c08:return v&&v<=0x03ffffffu&&!(v&3u);
 case 0xa02c10:return !v||v==0x80u;
 case 0xa02c68:case 0xa02e44:return !v;
 case 0xa02ce8:case 0xa02e48:
  return bus_read(b,IWL_CMD_PRPH,a,&now)&&v==(now&~1u);
 case 0xa02d0c:return v==0x00080000u||v==0x017f001fu;
 case 0xa02da8:return bus_read(b,IWL_CMD_PRPH,a,&now)&&v==(now|1u);
 case 0xa02e54:return v<=1;
 default:return 0;
 }
}
static int write_mmio(uint32_t a,uint32_t v){
 switch(a){
 case 0x460:return v<=IWL_CMD_LIMIT||
  (((v>>8)==4u||(v>>8)==5u)&&(v&0xffu)<256u);
 case 0x19d0:case 0x19e0:case 0x19e4:return v&&v<=0x0fffffffu&&!(v&15u);
 case 0x1bc8:return v&&v<=IWL_INIT_RX_PAGES&&!(v%IWL_RX_POST);
 case 0x1d20:case 0x1d60:case 0x1de0:return !v||v==0x80000008u;
 default:return 0;
 }
}
static int bus_write(void*ctx,enum iwl_cmd_space type,uint32_t a,uint32_t v){
 struct iwl8265_cmd_bus*b=ctx;
 switch(type){
 case IWL_CMD_MMIO:return write_mmio(a,v)&&wr(b,a,v);
 case IWL_CMD_PRPH:return can_write_prph(b,a,v)&&wr(b,0x444,selector(a))&&wr(b,0x44c,v);
 case IWL_CMD_SRAM:
  return ((a==b->sram+0x600u&&!v)||(a==b->sram+0x604u&&v==0x00400040u))&&wr(b,0x410,a)&&wr(b,0x418,v);
 }
 return 0;
}
int iwl8265_cmd_bus_bind(struct iwl8265_cmd_bus*b,const struct iwl8265_cmd_bar*bar,uint64_t epoch,
 uint32_t sram,uint32_t lo,uint32_t end){
 if(!b||!bar||!epoch||!sram||(sram&3u)||sram<lo||sram>=end||end-sram<IWL_CMD_SCD_END||
    !bar->guard||!bar->hold||!bar->release||!bar->read32||!bar->write32||!bar->sync||
    !bar->delay||!bar->contain)return 0;
 *b=(struct iwl8265_cmd_bus){.bar=bar,.epoch=epoch,.sram=sram,
  .io={b,bus_guard,bus_hold,bus_release,bus_read,bus_write,bus_sync,bus_delay,bus_contain}};
 return 1;
}
