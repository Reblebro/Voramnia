#include "virtio_state.h"
#include "io.h"
/* Legacy virtio-pci: queue 0, no MSI-X, one synchronous request in flight.
 * No guest physical hardware writes in normal builds. DMA memory never reused
 * after timeout; state disk requires exact capacity and authenticated-by-format
 * (not cryptographically authenticated) header before state_save writes. */
#ifdef VORAMNIA_VM_STORAGE
struct desc {uint64_t addr;uint32_t len;uint16_t flags,next;};
struct request {uint32_t type,reserved;uint64_t sector;};
static _Alignas(4096) unsigned char ring[12288];
static struct request req;
static unsigned char buffer[512];
static volatile unsigned char response;
static uint16_t port,queue_size,used_index,avail_index;
static volatile uint16_t*avail,*used;
static unsigned healthy;
#ifdef VORA_VM_FILES
#define VORA_FILE_LBA STATE_DISK_SECTORS
#define VORA_FILE_CAPACITY 4096u
_Static_assert(VORA_FILE_LBA+VF_VOLUME_BLOCKS<=VORA_FILE_CAPACITY,"File volume exceeds VM disk");
static unsigned sectors;
#else
#define sectors STATE_DISK_SECTORS
#endif
static void barrier(void){__asm__ volatile("mfence":::"memory");}
static int fail(void){healthy=0;outb(port+18,inb(port+18)|128);return 0;}
static int operation(uint32_t type,uint64_t sector,void*data){if(!healthy||(type!=4&&sector>=sectors))return 0;req.type=type;req.reserved=0;req.sector=sector;response=255;if(type==1)for(unsigned i=0;i<512;i++)buffer[i]=((const unsigned char*)data)[i];struct desc*d=(struct desc*)ring;d[0]=(struct desc){(uintptr_t)&req,16,1,1};if(type==4)d[1]=(struct desc){(uintptr_t)&response,1,2,0};else{d[1]=(struct desc){(uintptr_t)buffer,512,(uint16_t)(1|(type==0?2:0)),2};d[2]=(struct desc){(uintptr_t)&response,1,2,0};}avail[2+(avail_index%queue_size)]=0;barrier();avail[1]=++avail_index;barrier();outw(port+16,0);for(unsigned i=0;i<20000000;i++){if(used[1]!=used_index){barrier();volatile uint32_t*elem=(volatile uint32_t*)((volatile unsigned char*)used+4)+(used_index%queue_size)*2;if((uint16_t)(used[1]-used_index)!=1||elem[0]!=0||response!=0||(type==0&&elem[1]!=513)||(type!=0&&elem[1]!=1))return fail();used_index++;(void)inb(port+19);if(type==0)for(unsigned j=0;j<512;j++)((unsigned char*)data)[j]=buffer[j];return 1;}__asm__ volatile("pause");}return fail();}
static int read_sector(void*c,uint64_t s,void*p){(void)c;return operation(0,s,p);}
static int write_sector(void*c,uint64_t s,const void*p){(void)c;/* sector 0 is immutable; only layout, note and request sectors writable */
#ifdef VORA_VM_FILES
 if(sectors==VORA_FILE_CAPACITY&&s>VORA_FILE_LBA&&s<VORA_FILE_LBA+VF_VOLUME_BLOCKS)return operation(1,s,(void*)p);
#endif
#ifdef MOROS_VM_PREFS
 if(s>=1032u&&s<2048u)return operation(1,s,(void*)p);
#endif
 return ((s>=1&&s<=4)||s==6)&&operation(1,s,(void*)p);}
static int flush(void*c){(void)c;return operation(4,0,0);}
int virtio_state_init(const struct pci_inventory*inv,pci_read read,void*ctx,struct state_io*io){const struct pci_device*p=0;for(unsigned i=0;i<inv->count;i++){const struct pci_device*d=&inv->devices[i];if(d->vendor==0x1af4&&d->device==0x1001){if(p)return 0;p=d;}}if(!p||inv->count!=inv->total||read(ctx,p->bus,p->slot,p->func,0x2c)!=0x00021af4u)return 0;uint32_t bar=read(ctx,p->bus,p->slot,p->func,0x10);if(!(bar&1)||(bar&~3u)<0x100||(bar&~3u)>0xffc0)return 0;port=(uint16_t)(bar&~3u);if((uintptr_t)ring>>32)return 0;/* refuse a pre-enabled MSI-X transport; ordinary QEMU fixture disables it */
 uint32_t command=read(ctx,p->bus,p->slot,p->func,4);if(command&0x00100000u){unsigned off=read(ctx,p->bus,p->slot,p->func,0x34)&0xfc;for(unsigned n=0;off&&n<48;n++){if(off<0x40)return 0;uint32_t cap=read(ctx,p->bus,p->slot,p->func,(uint8_t)off);if((cap&255)==0x11&&(cap&0x80000000u))return 0;off=(cap>>8)&0xfc;}if(off)return 0;}
 outl(0xcf8,0x80000004u|((uint32_t)p->bus<<16)|((uint32_t)p->slot<<11)|((uint32_t)p->func<<8));outw(0xcfc,(uint16_t)(command|5|0x400));outb(port+18,0);if(inb(port+18)!=0)return 0;outb(port+18,1);outb(port+18,3);uint32_t features=inl(port);if(!(features&(1u<<9))||(features&(1u<<5)))return fail();if(inl(port+24)!=0)return fail();
#ifdef VORA_VM_FILES
 sectors=inl(port+20);if(sectors!=STATE_DISK_SECTORS&&sectors!=VORA_FILE_CAPACITY)return fail();
#else
 if(inl(port+20)!=STATE_DISK_SECTORS)return fail();
#endif
outl(port+4,1u<<9);outw(port+14,0);queue_size=inw(port+12);if(queue_size<3||queue_size>256||(queue_size&(queue_size-1)))return fail();for(unsigned i=0;i<sizeof ring;i++)ring[i]=0;avail=(volatile uint16_t*)(ring+16*queue_size);used=(volatile uint16_t*)(ring+((16*queue_size+6+2*queue_size+4095)&~4095u));avail[0]=1;used_index=avail_index=0;outl(port+8,(uint32_t)((uintptr_t)ring>>12));if(inl(port+8)!=(uint32_t)((uintptr_t)ring>>12))return fail();outb(port+18,7);healthy=1;io->ctx=0;io->read=read_sector;io->write=write_sector;io->flush=flush;struct state_layout layout;if(state_load(io,&layout)<0)return fail();return 1;}
#else
int virtio_state_init(const struct pci_inventory*i,pci_read r,void*c,struct state_io*io){(void)i;(void)r;(void)c;(void)io;return 0;}
#endif
