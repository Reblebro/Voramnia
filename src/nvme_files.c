#include "nvme_files.h"
#include "io.h"
#include <stddef.h>
#define DEPTH 8u
#ifdef VORA_AMALGAM_FILES
#include "amalgam.h"
#define NS_BLOCKS 32768u
#define VOLUME_BLOCKS NS_BLOCKS
#define SERIAL "VORA-AMALGAM-QEMU"
#else
#define NS_BLOCKS 4096u
#define VOLUME_BLOCKS VF_VOLUME_BLOCKS
#define SERIAL "VORA-FILES-QEMU"
#endif
#define WAIT 20000000u
typedef struct {uint32_t d[16];} sqe;
typedef struct {uint32_t d[4];} cqe;
_Static_assert(sizeof(sqe)==64&&sizeof(cqe)==16,"NVMe queue ABI");
typedef struct {sqe*sq;volatile cqe*cq;unsigned id,tail,head,phase;} queue;
static _Alignas(4096) sqe admin_sq[DEPTH],io_sq[DEPTH];
static _Alignas(4096) volatile cqe admin_cq[DEPTH],io_cq[DEPTH];
static _Alignas(4096) unsigned char data[4096];
static volatile unsigned char*mmio;
static queue admin,io;
static unsigned healthy,can_write,cid,claimed;
static void barrier(void){__asm__ volatile("mfence":::"memory");}
static uint32_t reg(unsigned off){return *(volatile uint32_t*)(mmio+off);}
static void set(unsigned off,uint32_t v){*(volatile uint32_t*)(mmio+off)=v;}
static void set64(unsigned off,uint64_t v){set(off,(uint32_t)v);set(off+4,(uint32_t)(v>>32));}
static int fail(void){healthy=0;can_write=0;return 0;}
static int ready(unsigned want){for(unsigned i=0;i<WAIT;i++){uint32_t s=reg(0x1c);if(s&2)return 0;if((s&1)==want)return 1;__asm__ volatile("pause");}return 0;}
static void clear(void*p,unsigned n){unsigned char*b=p;for(unsigned i=0;i<n;i++)b[i]=0;}
static void clear_queue(queue*q,sqe*s,volatile cqe*c,unsigned id){
 q->sq=s;q->cq=c;q->id=id;q->tail=q->head=0;q->phase=1;clear(s,sizeof(sqe)*DEPTH);
 for(unsigned i=0;i<DEPTH;i++)for(unsigned j=0;j<4;j++)c[i].d[j]=0;
}
/* One outstanding command. Static DMA buffers are never reused after failure. */
static int command(queue*q,unsigned op,unsigned ns,uint64_t prp,uint32_t d10,uint32_t d11,uint32_t d12){
 if(!healthy)return 0;
 unsigned tag=++cid&0xffffu;
 sqe*s=&q->sq[q->tail];clear(s,sizeof *s);
 s->d[0]=op|(tag<<16);s->d[1]=ns;s->d[6]=(uint32_t)prp;s->d[7]=(uint32_t)(prp>>32);
 s->d[10]=d10;s->d[11]=d11;s->d[12]=d12;
 q->tail=(q->tail+1)%DEPTH;barrier();set(0x1000+8*q->id,q->tail);
 for(unsigned i=0;i<WAIT;i++){
  uint32_t d3=q->cq[q->head].d[3];
  if((d3>>16&1u)==q->phase){
   barrier();uint32_t d2=q->cq[q->head].d[2];
   if((d3&0xffffu)!=tag||(d2>>16)!=q->id||(d2&0xffffu)!=q->tail||(d3>>17))return fail();
   q->head++;if(q->head==DEPTH){q->head=0;q->phase^=1;}
   barrier();set(0x1004+8*q->id,q->head);return 1;
  }
  if(reg(0x1c)&2)return fail();
  __asm__ volatile("pause");
 }
 return fail();
}
static uint64_t get(unsigned off,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)data[off+i]<<(8*i);return v;}
static int identity(void){
 static const char expected[]=SERIAL;
 for(unsigned i=0;i<20;i++){unsigned char v=i<sizeof expected-1?(unsigned char)expected[i]:' ';if(data[4+i]!=v)return 0;}
 return get(516,4)>=1;
}
static int transfer(unsigned op,unsigned n,void*p){
 if(!healthy||n>=VOLUME_BLOCKS||!p||(op==1&&(!n||!can_write)))return 0;
 if(op==1)for(unsigned i=0;i<VF_BLOCK;i++)data[i]=((const unsigned char*)p)[i];
 if(!command(&io,op,1,(uintptr_t)data,n,0,0))return 0;
 if(op==2)for(unsigned i=0;i<VF_BLOCK;i++)((unsigned char*)p)[i]=data[i];
 return 1;
}
static int rd(void*c,unsigned n,void*p){(void)c;return transfer(2,n,p);}
static int wr(void*c,unsigned n,const void*p){(void)c;return transfer(1,n,(void*)p);}
static int fl(void*c){(void)c;return healthy&&can_write&&command(&io,0,1,0,0,0,0);}
static int dma_mapped(struct vm*v,const void*p){
 uint64_t a=(uintptr_t)p,pa=0,flags=0;
 return !(a&4095)&&vm_lookup(v,a,&pa,&flags)&&pa==a&&(flags&VM_W)&&!(flags&VM_UC);
}
int nvme_files_init(const struct pci_inventory*inv,pci_read read,void*ctx,struct vm*v,vf_io*out){
 if(claimed||!inv||!read||!v||!out||inv->count!=inv->total)return 0;
 const struct pci_device*d=0;
 for(unsigned i=0;i<inv->count;i++){
  const struct pci_device*p=inv->devices+i;
  if(p->baseclass==1&&p->subclass==8&&p->prog_if==2){
   if(d||p->vendor!=0x1b36||p->device!=0x0010)return 0;
   d=p;
  }
 }
 if(!d)return 0;
 uint32_t lo=read(ctx,d->bus,d->slot,d->func,0x10),hi=read(ctx,d->bus,d->slot,d->func,0x14);
 if((lo&15)!=4)return 0;
 uint64_t bar=((uint64_t)hi<<32)|(lo&~15u);
 if(!bar||(bar&0x3fff)||bar>=VM_LIMIT-0x4000||!vm_map(v,bar,0x4000,VM_UC))return 0;
 if(!dma_mapped(v,admin_sq)||!dma_mapped(v,(const void*)admin_cq)||!dma_mapped(v,io_sq)||!dma_mapped(v,(const void*)io_cq)||!dma_mapped(v,data))return 0;
 claimed=1;mmio=(volatile unsigned char*)(uintptr_t)bar;
 uint32_t pci_cmd=read(ctx,d->bus,d->slot,d->func,4);
 outl(0xcf8,0x80000004u|((uint32_t)d->bus<<16)|((uint32_t)d->slot<<11)|((uint32_t)d->func<<8));outw(0xcfc,(uint16_t)(pci_cmd|0x406u));
 if((read(ctx,d->bus,d->slot,d->func,4)&0x406u)!=0x406u)return fail();
 uint32_t cap=reg(0),caphi=reg(4);
 if((cap&0xffffu)<DEPTH-1||(caphi&15u)||!(caphi&(1u<<5))||(caphi&(15u<<16))||!reg(8))return fail();
 set(0x0c,0xffffffffu);
 set(0x14,reg(0x14)&~1u);if(!ready(0))return fail();
 clear_queue(&admin,admin_sq,admin_cq,0);clear_queue(&io,io_sq,io_cq,1);
 set(0x24,(DEPTH-1)|((DEPTH-1)<<16));set64(0x28,(uintptr_t)admin_sq);set64(0x30,(uintptr_t)admin_cq);
 set(0x14,1u|(6u<<16)|(4u<<20));if(!ready(1))return fail();
 healthy=1;
 clear(data,sizeof data);
 if(!command(&admin,6,0,(uintptr_t)data,1,0,0)||!identity())return fail();
 /* NN is the maximum namespace identifier, not the active count.
  * Independently require exactly the one explicitly prepared namespace. */
 clear(data,sizeof data);
 if(!command(&admin,6,0,(uintptr_t)data,2,0,0)||get(0,4)!=1)return fail();
 for(unsigned i=4;i<4096;i++)if(data[i])return fail();
 clear(data,sizeof data);
 if(!command(&admin,6,1,(uintptr_t)data,0,0,0))return fail();
 unsigned fmt=data[26]&15u;
 if(get(0,8)!=NS_BLOCKS||get(8,8)!=NS_BLOCKS||(data[26]&0x10u)||fmt>data[25]||get(128+4*fmt,2)||data[130+4*fmt]!=9)return fail();
 if(!command(&admin,5,0,(uintptr_t)io_cq,1u|((DEPTH-1)<<16),1,0))return fail();
 if(!command(&admin,1,0,(uintptr_t)io_sq,1u|((DEPTH-1)<<16),1u|(1u<<16),0))return fail();
 unsigned char header[VF_BLOCK],expected[VF_BLOCK];
#ifdef VORA_AMALGAM_FILES
 va_header(expected,NS_BLOCKS);
#else
 vf_format_header(expected);
#endif
 if(!rd(0,0,header))return fail();
 for(unsigned i=0;i<VF_BLOCK;i++)if(header[i]!=expected[i])return fail();
 can_write=1;out->ctx=0;out->read=rd;out->write=wr;out->flush=fl;return 1;
}
