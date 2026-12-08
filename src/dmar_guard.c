#include "dmar_guard.h"
enum { DMAR_HEADER=48, REG_VERSION=0, REG_CAP=8, REG_GSTS=0x1c, REG_PMEN=0x64 };
static uint64_t le(const uint8_t*p,unsigned n){
 uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static int scopes(const uint8_t*p,size_t n){
 for(size_t i=0;i<n;){
  if(n-i<8)return 0;
  unsigned size=p[i+1];
  if(size<8||size>n-i||(size&1))return 0;
  for(unsigned j=6;j<size;j+=2)if(p[i+j]>31||p[i+j+1]>7)return 0;
  i+=size;
 }
 return 1;
}
int dmar_guard_parse(struct dmar_guard*g,const void*table,size_t size){
 if(!g)return 0;
 g->valid=g->units=g->regions=g->require_translation=g->segment0_covered=0;
 const uint8_t*d=table;
 /* Do not infer identity mode from an absent table. Bound all walks. */
 if(!d||size<DMAR_HEADER||size>16384||le(d,4)!=0x52414d44u||le(d+4,4)!=size||
    d[36]<31||d[36]>62)return 0;
 uint8_t checksum=0;
 for(size_t i=0;i<size;i++)checksum=(uint8_t)(checksum+d[i]);
 if(checksum)return 0;
 unsigned cover0=0;
 for(size_t i=DMAR_HEADER;i<size;){
  const uint8_t*p=d+i;
  if(size-i<4)return 0;
  unsigned type=(unsigned)le(p,2),n=(unsigned)le(p+2,2);
  if(n<4||n>size-i)return 0;
  if(type==0){
   if(n<16||!scopes(p+16,n-16)||(p[4]&~1u))return 0;
   const uint64_t addr=le(p+8,8);
   if(addr<0x100000||(addr&4095)||addr>=(1ull<<47))return 0;
   if(le(p+6,2)==0){
    if(g->units==DMAR_MAX_UNITS)return 0;
    for(unsigned u=0;u<g->units;u++)if(g->regs[u]==addr)return 0;
    g->regs[g->units++]=addr;
    if(p[4]&1)cover0++;
   }
  }else if(type==1){
   if(n<32||!scopes(p+24,n-24)||g->regions==DMAR_MAX_RESERVED)return 0;
   const uint64_t lo=le(p+8,8),limit=le(p+16,8);
   if(limit<lo||limit==UINT64_MAX||(lo&4095)||((limit+1)&4095))return 0;
   g->reserved[g->regions++]=(struct dmar_region){lo,limit+1};
  }else{
   /* Other standard descriptors are not sources of a DMA identity grant.
      Refuse unknown structures rather than guessing their scope. */
   if(type==2||type==5){if(n<8||!scopes(p+8,n-8))return 0;}
   else if(type==3){if(n!=20)return 0;}
   else if(type==4){if(n<9||p[n-1])return 0;}
   else return 0;
  }
  i+=n;
 }
 if(!g->units||cover0>1)return 0;
 g->segment0_covered=cover0;
 g->require_translation=(d[37]&4)!=0; /* DMA_CTRL_PLATFORM_OPT_IN. */
 g->valid=1;return 1;
}
enum dmar_identity dmar_guard_identity(const struct dmar_guard*g,dmar_read_regs read,void*ctx){
 if(!g||!g->valid||!read||!g->units||g->units>DMAR_MAX_UNITS)return DMAR_UNKNOWN;
 if(g->require_translation)return DMAR_POLICY;
 for(unsigned u=0;u<g->units;u++){
  uint32_t version=0,cap=0,state=0,again=0;
  if(!read(ctx,g->regs[u],REG_VERSION,&version)||version==UINT32_MAX||
     ((version>>4)&15)==0||!read(ctx,g->regs[u],REG_CAP,&cap)||cap==UINT32_MAX||
     !read(ctx,g->regs[u],REG_GSTS,&state)||
     !read(ctx,g->regs[u],REG_GSTS,&again)||state==UINT32_MAX||state!=again)
   return DMAR_UNKNOWN;
  if(state&((1u<<31)|(1u<<26)|(1u<<25)))return DMAR_ACTIVE;
  if(cap&((1u<<5)|(1u<<6))){
   uint32_t protected=0;
   if(!read(ctx,g->regs[u],REG_PMEN,&protected)||protected==UINT32_MAX)return DMAR_UNKNOWN;
   if(protected&((1u<<31)|1u))return DMAR_ACTIVE;
  }
 }
 /* This is a checked identity path, NOT a protection domain or guarantee
    that the device's private DMA engines are stopped. */
 return g->segment0_covered?DMAR_IDENTITY:DMAR_PARTIAL;
}
int dmar_guard_exclusion(const struct dmar_guard*g,uint64_t base,uint64_t bytes,uint64_t*next){
 if(!g||!g->valid||!bytes||!next||g->regions>DMAR_MAX_RESERVED||base>UINT64_MAX-bytes)return -1;
 uint64_t original=base;
 for(unsigned i=0;i<g->regions;i++){
  struct dmar_region r=g->reserved[i];
  if(original<r.end&&r.begin<original+bytes&&base<r.end)base=r.end;
 }
 *next=base;return base!=original;
}
