#include "iwl8265_paging.h"
#include "iwl8265_upload.h"

/* Exact original 8265 API-36 image. The authenticated runtime paging
 * section has 39 pages: four full blocks and seven pages in block 5. */
enum { CSS_BYTES=0x298,CSS_SRAM=0x440000,DATA_SRAM=0x1000000,FINAL_PAGES=7 };
static int apart(uint64_t a,size_t n,uint64_t b,size_t m){
 return n<=UINT64_MAX-a&&m<=UINT64_MAX-b&&(a+n<=b||b+m<=a);
}
static size_t used(unsigned i){
 return !i?CSS_BYTES:i==IWL_PG_BLOCKS?FINAL_PAGES*IWL_PG_PAGE:IWL_PG_BLOCK;
}
static const uint8_t *slice(const struct iwl8265_pager*p,unsigned i){
 return p->source+(i?p->data_off+(i-1u)*IWL_PG_BLOCK:p->css_off);
}
static void w32(uint8_t*p,uint32_t value){
 for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(value>>(8*i));
}
void iwl8265_paging_abort(struct iwl8265_pager*p){if(p)p->phase=IWL_PG_FAILED;}
int iwl8265_paging_prepare(struct iwl8265_pager*p,const void*blob,size_t n,
 const struct iwl8265_fw_profile*f,const struct iwl_pg_dma map[IWL_PG_WINDOWS],uint64_t adapter,uint64_t epoch){
 if(!p||!map||!f||!blob||!apart((uintptr_t)p,sizeof(*p),(uintptr_t)map,IWL_PG_WINDOWS*sizeof(*map))||
    !apart((uintptr_t)p,sizeof(*p),(uintptr_t)f,sizeof(*f))||
    !apart((uintptr_t)p,sizeof(*p),(uintptr_t)blob,n))return 0;
 *p=(struct iwl8265_pager){0};
 struct iwl8265_image image;
 if(!adapter||!epoch||f->paging_bytes!=IWL_PG_DATA_BYTES||f->paging_abi!=1||
    !iwl8265_firmware_matches(blob,n)||!iwl8265_parse(blob,n,&image))return 0;
 unsigned seen=0;
 for(unsigned i=0;i<image.used;i++){
  const struct iwl8265_span*s=image.span+i;
  if(s->phase!=IWL8265_RUNTIME||s->region!=IWL8265_PAGING)continue;
  if(s->offset>n||s->length>n-s->offset)return 0;
  if(!seen&&s->raw_destination==CSS_SRAM&&s->length==CSS_BYTES)p->css_off=s->offset;
  else if(seen==1&&s->raw_destination==DATA_SRAM&&s->length==IWL_PG_DATA_BYTES)p->data_off=s->offset;
  else return 0;
  seen++;
 }
 if(seen!=2||!p->css_off||!p->data_off)return 0;
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++){
  const struct iwl_pg_dma*m=map+i;
  const size_t want=i?IWL_PG_BLOCK:IWL_PG_PAGE;
  const uintptr_t host=(uintptr_t)m->host;
  if(!host||!m->bus||((host|m->bus)&(want-1u))||m->bytes!=want||m->bus>(1ull<<36)-want||
     !apart(host,want,(uintptr_t)blob,n)||!apart(host,want,(uintptr_t)p,sizeof(*p))||
     !apart(host,want,(uintptr_t)map,IWL_PG_WINDOWS*sizeof(*map))||
     !apart(host,want,(uintptr_t)f,sizeof(*f)))return 0;
  for(unsigned j=0;j<i;j++)
   if(!apart(host,want,(uintptr_t)map[j].host,map[j].bytes)||
      !apart(m->bus,want,map[j].bus,map[j].bytes))return 0;
  p->window[i]=*m;
 }
 p->source=blob;p->source_bytes=n;p->adapter=adapter;p->epoch=epoch;
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++){
  uint8_t*out=p->window[i].host;
  const uint8_t*in=slice(p,i);
  const size_t live=used(i);
  for(size_t j=0;j<p->window[i].bytes;j++)out[j]=j<live?in[j]:0;
 }
 p->phase=IWL_PG_STAGED;
 return 1;
}
int iwl8265_paging_payload(struct iwl8265_pager*p,uint64_t adapter,uint64_t epoch,
 int alive_and_synced,uint8_t out[IWL_PG_CMD_BYTES]){
 if(!p||!out||p->phase!=IWL_PG_STAGED||p->adapter!=adapter||p->epoch!=epoch||
    alive_and_synced!=1)return 0;
 if(!apart((uintptr_t)out,IWL_PG_CMD_BYTES,(uintptr_t)p,sizeof(*p))||
    !apart((uintptr_t)out,IWL_PG_CMD_BYTES,(uintptr_t)p->source,p->source_bytes)||
    !iwl8265_firmware_matches(p->source,p->source_bytes))goto failed;
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++){
  const uint8_t*v=p->window[i].host,*s=slice(p,i);
  if(!apart((uintptr_t)out,IWL_PG_CMD_BYTES,(uintptr_t)v,p->window[i].bytes))goto failed;
  const size_t live=used(i);
  for(size_t j=0;j<p->window[i].bytes;j++)if(v[j]!=(j<live?s[j]:0))goto failed;
 }
 for(unsigned i=0;i<IWL_PG_CMD_BYTES;i++)out[i]=0;
 w32(out,0x300u|FINAL_PAGES);w32(out+4,15);w32(out+8,IWL_PG_BLOCKS);
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++)w32(out+12+4*i,(uint32_t)(p->window[i].bus>>12));
 p->phase=IWL_PG_PENDING;
 return 1;
failed:
 iwl8265_paging_abort(p);return 0;
}
int iwl8265_paging_ack(struct iwl8265_pager*p,uint64_t adapter,uint64_t epoch,int accepted){
 if(!p||p->phase!=IWL_PG_PENDING||p->epoch!=epoch||p->adapter!=adapter)return 0;
 if(accepted!=1){iwl8265_paging_abort(p);return 0;}
 p->phase=IWL_PG_READY;return 1;
}
int iwl8265_paging_ready(const struct iwl8265_pager*p,uint64_t adapter,uint64_t epoch){
 return p&&p->phase==IWL_PG_READY&&p->epoch==epoch&&p->adapter==adapter;
}
