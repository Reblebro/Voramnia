#include "vm.h"
static uint64_t *new_table(struct vm*v){if(v->used>=v->capacity)return 0;uint64_t*t=v->pool[v->used++];for(unsigned i=0;i<512;i++)t[i]=0;return t;}
int vm_init(struct vm*v,uint64_t (*pool)[512],size_t count){if(!pool||((uintptr_t)pool&4095)||!count||count>4096)return 0;v->pool=pool;v->capacity=count;v->used=0;return new_table(v)!=0;}
static uint64_t *child(struct vm*v,uint64_t*entry){if(*entry&VM_P)return (*entry&VM_LARGE)?0:(uint64_t*)(uintptr_t)(*entry&VM_ADDR);uint64_t*t=new_table(v);if(t)*entry=(uintptr_t)t|VM_P|VM_W;return t;}
/* Identity mappings only. Earlier explicit device mappings take precedence over RAM.
 * A conflicting cache mode over a pre-existing large mapping is rejected. */
int vm_map(struct vm*v,uint64_t a,uint64_t size,uint64_t flags){if(!v->used||!size||a>=VM_LIMIT||size>VM_LIMIT-a||(flags!=0&&flags!=VM_UC))return 0;uint64_t end=(a+size+4095)&~4095ULL;a&=~4095ULL;if(!a)a=4096;for(;a<end;){uint64_t *l3=child(v,&v->pool[0][a>>39&511]);if(!l3)return 0;uint64_t*l2=child(v,&l3[a>>30&511]);if(!l2)return 0;uint64_t*e=&l2[a>>21&511];if((*e&(VM_P|VM_LARGE))==(VM_P|VM_LARGE)){if(flags&&(*e&VM_UC)!=flags)return 0;uint64_t next=(a+0x200000)&~0x1fffffULL;a=next<end?next:end;continue;}if(!(*e&VM_P)&&!(a&0x1fffff)&&end-a>=0x200000&&!flags){*e=a|VM_P|VM_W|VM_LARGE;a+=0x200000;continue;}uint64_t*l1=child(v,e);if(!l1)return 0;uint64_t*p=&l1[a>>12&511];if(!(*p&VM_P))*p=a|VM_P|VM_W|flags;else if(flags&&(*p&VM_UC)!=flags)return 0;a+=4096;}return 1;}
int vm_lookup(const struct vm*v,uint64_t a,uint64_t*physical,uint64_t*flags){if(!v->used||a>=VM_LIMIT)return 0;const uint64_t*t=v->pool[0];for(int shift=39;shift>=12;shift-=9){uint64_t e=t[a>>shift&511];if(!(e&VM_P))return 0;if(shift==12||(shift==21&&(e&VM_LARGE))){uint64_t mask=(1ULL<<shift)-1;if(physical)*physical=(e&VM_ADDR&~mask)|(a&mask);if(flags)*flags=e&~VM_ADDR;return 1;}t=(const uint64_t*)(uintptr_t)(e&VM_ADDR);}return 0;}
/* Install a new page only. Caller owns this VM and publishes/invlpg
 * before the first access; no existing mapping can be downgraded. */
int vm_map_ro_uc_page(struct vm*v,uint64_t at){
 if(!v||!v->pool||!at||(at&4095)||at>=VM_LIMIT||vm_lookup(v,at,0,0)||
    !vm_map(v,at,4096,VM_UC))return 0;
 uint64_t*t=v->pool[0];
 for(int shift=39;shift>12;shift-=9){
  const uint64_t e=t[(at>>shift)&511];
  if(!(e&VM_P)||(e&VM_LARGE))return 0;
  t=(uint64_t*)(uintptr_t)(e&VM_ADDR);
 }
 uint64_t*p=&t[(at>>12)&511];
 if((*p&(VM_P|VM_UC))!=(VM_P|VM_UC)||(*p&VM_ADDR)!=at)return 0;
 *p&=~VM_W;
 return 1;
}
static uint64_t readle(const unsigned char*p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(i*8);return v;}
int vm_firmware_ram(struct vm*v,const void*map,size_t len,size_t stride){if(!map||stride<40||!len||len%stride||len/stride>8192)return 0;const unsigned char*p=map;for(size_t i=0;i<len;i+=stride){uint64_t type=readle(p+i,4),a=readle(p+i+8,8),n=readle(p+i+24,8);if(!n)continue;if(!((type>=1&&type<=7)||type==9||type==10||type==14))continue;if((a&4095)||a>=VM_LIMIT||n>(VM_LIMIT-a)/4096||!vm_map(v,a,n*4096,0))return 0;}return 1;}

/* Verify PAT index zero and a writable identity mapping throughout the window.
 * paging() has already verified that PAT index zero is WB. The firmware memory
 * map is checked separately by the DMA caller. No leaf is modified here. */
int vm_wb_identity(const struct vm*v,uint64_t begin,uint64_t size){
 if(!v||!v->pool||!v->used||!begin||!size||((begin|size)&4095)||
    begin>=VM_LIMIT||size>VM_LIMIT-begin)return 0;
 const uint64_t end=begin+size;
 for(uint64_t at=begin;at<end;){
  const uint64_t*t=v->pool[0];unsigned leaf=0;
  for(int shift=39;shift>=12;shift-=9){
   uint64_t e=t[(at>>shift)&511];
   if((e&(VM_P|VM_W))!=(VM_P|VM_W))return 0;
   if(shift==12||((shift==21)&&(e&VM_LARGE))){
    const uint64_t mask=(1ULL<<shift)-1;
    const uint64_t pat=shift==12?(1ULL<<7):(1ULL<<12);
    if((e&(VM_UC|pat))||(e&VM_ADDR&~mask)!=(at&~mask)||
       (shift==21&&(e&VM_ADDR&mask)))return 0;
    leaf=(unsigned)shift;break;
   }
   if((e&VM_LARGE)||!(e&VM_ADDR))return 0;
   t=(const uint64_t*)(uintptr_t)(e&VM_ADDR);
  }
  if(!leaf)return 0;
  const uint64_t mask=(1ULL<<leaf)-1;
  at=(at&~mask)+(1ULL<<leaf);
 }
 return 1;
}
