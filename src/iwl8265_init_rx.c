#include "iwl8265_init_rx.h"

_Static_assert((unsigned)IWL_INIT_RX_PAGES<(unsigned)IWL_RX_SLOTS,"finite INIT RX cannot wrap");
_Static_assert(IWL_INIT_RX_PAGES%IWL_RX_POST==0,"whole hardware batches");
static uint32_t le32(const uint8_t*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void put32(uint8_t*p,uint32_t v){
 for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));
}
static int separate(uint64_t a,size_t n,uint64_t b,size_t m){
 return n<=UINT64_MAX-a&&m<=UINT64_MAX-b&&(a+n<=b||b+m<=a);
}
static int dma_range(uint64_t bus,size_t n){
 return bus&&!(bus&(IWL_RX_PAGE-1u))&&n&&n<=(1ull<<36)&&bus<=(1ull<<36)-n;
}
void iwl8265_init_rx_abort(struct iwl8265_init_rx*q){
 if(q){q->valid=0;iwl8265_command_abort(q->command);}
}
int iwl8265_init_rx_prepare(struct iwl8265_init_rx*q,void*memory,size_t n,uint64_t bus){
 if(!q||!separate((uintptr_t)q,sizeof(*q),(uintptr_t)memory,n))return 0;
 *q=(struct iwl8265_init_rx){0};
 q->alive=IWL8265_ALIVE_INVALID;
 if(!memory||n!=IWL_INIT_RX_BYTES||((uintptr_t)memory&(IWL_RX_PAGE-1u))||
    !dma_range(bus,n))return 0;
 q->memory=memory;q->bus=bus;
 q->descriptor_reg=(uint32_t)(bus>>8);
 q->status_reg=(uint32_t)((bus+IWL_RX_STATUS)>>4);
 for(size_t i=0;i<n;i++)q->memory[i]=0;
 q->valid=1;
 return 1;
}
static int geometry(const struct iwl8265_init_rx*q){
 return q&&q->valid&&q->memory&&q->next<=q->posted&&q->posted<=IWL_INIT_RX_PAGES&&
        (!q->command||q->command->state!=IWL_CMD_FAILED)&&
        !(q->posted%IWL_RX_POST)&&(q->staged==q->posted||
        (q->staged==q->posted+IWL_RX_POST&&q->staged<=IWL_INIT_RX_PAGES));
}
static uint32_t descriptor(const struct iwl8265_init_rx*q,unsigned i){
 return (uint32_t)((q->bus+(i+1ull)*IWL_RX_PAGE)>>8);
}
static int layout_matches(const struct iwl8265_init_rx*q,unsigned count){
 for(unsigned i=0;i<IWL_RX_SLOTS;i++){
  const uint32_t want=i<count?descriptor(q,i):0;
  if(le32(q->memory+4*i)!=want)return 0;
 }
 return 1;
}
int iwl8265_init_rx_stage(struct iwl8265_init_rx*q){
 if(!geometry(q)){iwl8265_init_rx_abort(q);return 0;}
 if((q->command&&q->command->state==IWL_CMD_DONE)||
    q->staged!=q->posted||q->posted==IWL_INIT_RX_PAGES||
    q->posted-q->next>IWL_RX_POST)return 0;
 if(!layout_matches(q,q->posted)){iwl8265_init_rx_abort(q);return 0;}
 q->staged=q->posted+IWL_RX_POST;
 for(unsigned i=q->posted;i<q->staged;i++)put32(q->memory+4*i,descriptor(q,i));
 return 1;
}
int iwl8265_init_rx_publish(struct iwl8265_init_rx*q,uint32_t*index){
 if(!geometry(q)){iwl8265_init_rx_abort(q);return 0;}
 if(!index||q->staged==q->posted||
    (q->command&&q->command->state==IWL_CMD_DONE))return 0;
 if(!separate((uintptr_t)index,sizeof(*index),(uintptr_t)q,sizeof(*q))||
    !separate((uintptr_t)index,sizeof(*index),(uintptr_t)q->memory,IWL_INIT_RX_BYTES)||
    !layout_matches(q,q->staged)){iwl8265_init_rx_abort(q);return 0;}
 *index=q->posted=q->staged;
 return 1;
}
static int closed_index(const struct iwl8265_init_rx*q,unsigned*closed){
 if(!geometry(q))return 0;
 const uint8_t*p=q->memory+IWL_RX_STATUS;
 *closed=p[0]|((unsigned)(p[1]&15u)<<8);
 return *closed>=q->next&&*closed<=q->posted; /* never wrap, trust only posted pages */
}
static const uint8_t *page_at(const struct iwl8265_init_rx*q,unsigned i){
 return q->memory+(size_t)(i+1)*IWL_RX_PAGE;
}
static int open_commands(struct iwl8265_init_rx*q,struct iwl8265_command*c,unsigned image,
 const struct iwl8265_fw_profile*profile,uint32_t scd,uint32_t low,uint32_t high,
 const struct iwl8265_init_command_buffers*b,int (*scheduler)(void*,uint32_t*),void*ctx){
 unsigned closed=0;
 if(!q||!q->valid)return -1;
 if(q->command||image>IWL8265_RUNTIME)return -1;
 const int runtime=image==IWL8265_RUNTIME;
 if(!c||!b||!profile||!b->tx||(!runtime&&(!b->nvm||b->nvm_bytes<IWL_NVM_LIMIT))||
    b->tx_bytes!=(runtime?IWL_CMD_RT_BYTES:IWL_CMD_ARENA_BYTES)||(runtime&&(b->nvm||b->nvm_bytes))||
    ((uintptr_t)b->tx&(IWL_RX_PAGE-1u))||
    !closed_index(q,&closed)||!layout_matches(q,q->staged)||
    !dma_range(b->tx_bus,b->tx_bytes)||
    !separate(q->bus,IWL_INIT_RX_BYTES,b->tx_bus,b->tx_bytes)||
    !separate((uintptr_t)q->memory,IWL_INIT_RX_BYTES,(uintptr_t)c,sizeof(*c))||
    !separate((uintptr_t)q->memory,IWL_INIT_RX_BYTES,(uintptr_t)b->tx,b->tx_bytes)||
    !separate((uintptr_t)q->memory,IWL_INIT_RX_BYTES,(uintptr_t)b->nvm,b->nvm_bytes)||
    !separate((uintptr_t)q,sizeof(*q),(uintptr_t)c,sizeof(*c))||
    !separate((uintptr_t)q,sizeof(*q),(uintptr_t)b->tx,b->tx_bytes)||
    !separate((uintptr_t)q,sizeof(*q),(uintptr_t)b->nvm,b->nvm_bytes)){
  iwl8265_init_rx_abort(q);return -1;
 }
 while(q->next<closed){
  const uint8_t*p=page_at(q,q->next++);
  for(size_t at=0;at<IWL_RX_PAGE;){
   const uint32_t tag=le32(p+at);
   if(tag==0x55550000u)break;
   const unsigned len=tag&0x3fffu;
   if((tag&0x3f0000u)||len<4||len>IWL_RX_PAGE-at-4)goto failed;
   if(p[at+4]==1&&p[at+5]==0&&(p[at+7]&0x80)){
    const enum iwl8265_alive_state alive=iwl8265_rx_alive(p+at,len+4u);
    q->alive=alive;
    if(alive!=IWL8265_ALIVE_OK||
       (scheduler&&(!scheduler(ctx,&scd)||!scd)))goto failed;
    if(!iwl8265_command_begin(c,image,profile,p+at,len+4,scd,low,high,
                              b->tx,b->tx_bytes,b->tx_bus,b->nvm,b->nvm_bytes))goto failed;
    /* No request can have been posted before ALIVE. Remaining frames
       on this page aren't command replies and cannot retire slots. */
    q->command=c;
    return 1;
   }
   at+=(len+4+63u)&~63u;
  }
 }
 return 0;
failed:
 iwl8265_init_rx_abort(q);return -1;
}
int iwl8265_init_rx_open_commands(struct iwl8265_init_rx*q,struct iwl8265_command*c,
 const struct iwl8265_fw_profile*p,uint32_t scd,uint32_t low,uint32_t high,
 const struct iwl8265_init_command_buffers*b){
 return open_commands(q,c,IWL8265_INIT,p,scd,low,high,b,0,0);
}
int iwl8265_init_rx_open_live_commands(struct iwl8265_init_rx*q,struct iwl8265_command*c,
 const struct iwl8265_fw_profile*p,uint32_t low,uint32_t high,
 const struct iwl8265_init_command_buffers*b,int (*read_scd)(void*,uint32_t*),void*ctx){
 if(!read_scd)return -1;
 return open_commands(q,c,IWL8265_INIT,p,0,low,high,b,read_scd,ctx);
}
#ifdef VORAMNIA_8265_RUNTIME_LAB
int iwl8265_init_rx_open_runtime(struct iwl8265_init_rx*q,struct iwl8265_command*c,
 const struct iwl8265_fw_profile*p,uint32_t low,uint32_t high,
 const struct iwl8265_init_command_buffers*b,int (*read_scd)(void*,uint32_t*),void*ctx){
 if(!read_scd)return -1;
 return open_commands(q,c,IWL8265_RUNTIME,p,0,low,high,b,read_scd,ctx);
}
#endif
enum iwl_nvm_result iwl8265_init_rx_drain(struct iwl8265_init_rx*q){
 unsigned closed=0;
 if(!q||!q->valid||!q->command)return IWL_NVM_ERROR;
 if(q->command->state==IWL_CMD_FAILED||!closed_index(q,&closed)){
  iwl8265_init_rx_abort(q);return IWL_NVM_ERROR;
 }
 enum iwl_nvm_result result=IWL_NVM_IGNORE;
 while(q->next<closed){
  const uint8_t*p=page_at(q,q->next++);
  const enum iwl_nvm_result r=iwl8265_command_rx_page(q->command,p,IWL_RX_PAGE);
  if(r==IWL_NVM_ERROR){iwl8265_init_rx_abort(q);return r;}
  if(r!=IWL_NVM_IGNORE)result=r;
 }
 return result;
}
