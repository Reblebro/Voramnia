#include "iwl8265_route.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct mock {
 uint32_t root[64],ep[64];
 unsigned sibling,changed,writes,fail_after_write,bad_link,slot_changes_on_enable,fail_write;
 uint16_t writes_to[5];
} m;
static struct pci_inventory inventory;
static const struct pcie_target card={0x24fd8086,0x02800078,2,0,0};

static uint32_t read(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint8_t o){
 assert(ctx==&m&&!(o&3));
 if(b==0&&s==0x1c&&!f)return m.root[o/4];
 if(b==2&&!s&&!f)return m.ep[o/4];
 if(b==2&&s==15&&f==7&&m.sibling)return 0x12348086; /* Not in reported inventory. */
 return UINT32_MAX;
}
static int change(void*ctx,const struct pcie_target*d,uint16_t from,uint16_t to){
 assert(ctx==&m&&d->bus==0&&d->slot==0x1c&&!d->function);
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 assert((from^to)==4||(from^to)==0x400);
#else
 assert((from^to)==4);
#endif
 assert((uint16_t)m.root[1]==from);
 assert(m.writes<5);
 m.writes_to[m.writes++]=to;
 m.root[1]=(m.root[1]&0xffff0000u)|to;
 if(m.slot_changes_on_enable&&(to&4))m.root[0x58/4]^=1u<<24;
 return (!m.fail_after_write||m.writes>1)&&m.fail_write!=m.writes;
}
static const struct iwl8265_route_io io={&m,read,change};
static void fixture(void){
 memset(&m,0,sizeof m);
 memset(&inventory,0,sizeof inventory);
 inventory.count=inventory.total=2;
 inventory.devices[0]=(struct pci_device){.slot=0x1c,.baseclass=6,.subclass=4,.vendor=0x8086,.device=0x9d10};
 inventory.devices[1]=(struct pci_device){.bus=2,.baseclass=2,.subclass=0x80,.vendor=0x8086,.device=0x24fd};
 m.root[0]=0x9d108086;
 m.root[1]=0x02100002u; /* Both MSE and W1C/status next to the command word. */
 m.root[2]=0x060400f1;m.root[3]=0x10000;
 m.root[6]=0x020200;m.root[0x34/4]=0x40;
 m.root[0x40/4]=0x00428010; /* Gen2 PCIe root port capability, not Hot Plug slot. */
 m.root[0x50/4]=0x00110000; /* Link speed Gen1, width x1, no training. */
 m.root[0x80/4]=0x00009001; /* D0 power management. */
 m.root[0x90/4]=5;          /* MSI off. */
 m.ep[0]=card.id;m.ep[1]=0x00100402;m.ep[2]=card.classrev;
}
static int open(struct iwl8265_route*r){
 *r=(struct iwl8265_route){0};
 return iwl8265_route_open(r,&io,&inventory,&card);
}
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
static void fixed_slot_fixture(void){
 fixture();
 m.root[0x40/4]|=1u<<24;
 m.root[0x54/4]=1u<<18; /* No hot-plug mechanisms. */
 m.root[0x58/4]=0x004003c0u; /* Present, and inert indicator defaults. */
}
#endif
static void rejected(enum iwl8265_route_detail expected){
 struct iwl8265_route r;
 struct iwl8265_route_io read_only=io;
 read_only.change=0;
 const enum iwl8265_route_detail observed=iwl8265_route_inspect(&read_only,&inventory,&card);
 if(observed!=expected)fprintf(stderr,"expected route reason %u, got %u\n",(unsigned)expected,(unsigned)observed);
 assert(observed==expected&&!m.writes);
 assert(!open(&r)&&r.result==IWL_ROUTE_REFUSED&&r.detail==expected&&!m.writes);
 assert(iwl8265_route_close(&r,1)&&!m.writes);
}
int main(void){
 struct iwl8265_route r;
 fixture();
 assert(!iwl8265_route_inspect(&io,&inventory,&card)&&!m.writes);
 assert(open(&r)&&r.result==IWL_ROUTE_OPENED&&m.root[1]==0x02100006&&m.writes==1);
 assert(iwl8265_route_ready(&r)&&iwl8265_route_close(&r,1)&&m.root[1]==0x02100002&&m.writes==2);
 assert(iwl8265_route_close(&r,1)&&!iwl8265_route_ready(&r)&&m.writes==2);
 fixture();m.root[1]|=4;m.sibling=1;
 assert(open(&r)&&r.result==IWL_ROUTE_ALREADY_OPEN&&iwl8265_route_close(&r,1)&&!m.writes&&m.root[1]==0x02100006);
 fixture();m.sibling=1;assert(!open(&r)&&r.result==IWL_ROUTE_REFUSED&&!m.writes);
 fixture();m.root[6]|=1u<<16;assert(!open(&r)&&!m.writes); /* subordinate range shares other buses */
 fixture();m.ep[1]|=4;assert(!open(&r)&&!m.writes); /* endpoint must be quiescent first */
 fixture();m.root[0x90/4]|=1u<<16;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x90/4]=0x80000011;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x5c/4]=8;assert(!open(&r)&&!m.writes); /* PME interrupt armed */
 fixture();m.root[0x3c/4]=1u<<8;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x40/4]|=1u<<24;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x50/4]|=1u<<27;assert(!open(&r)&&!m.writes); /* training */
 fixture();m.root[0x84/4]=3; /* also D3 on PMCSR */
 assert(!open(&r)&&!m.writes);
 fixture();m.fail_after_write=1;
 assert(!open(&r)&&m.writes==1&&r.attempted&&r.result==IWL_ROUTE_CHANGED);
 assert(iwl8265_route_close(&r,1)&&m.writes==2&&m.root[1]==0x02100002);
 fixture();assert(open(&r));m.root[1]|=8u;
 assert(!iwl8265_route_ready(&r)&&r.result==IWL_ROUTE_CHANGED&&!iwl8265_route_close(&r,1)&&m.writes==1);
 fixture();assert(open(&r));m.sibling=1;
 assert(!iwl8265_route_close(&r,1)&&r.result==IWL_ROUTE_RESTORE_UNCERTAIN&&m.writes==1);
 /* Owner's post-Linux topology and command flags. Linux has already
    configured forwarding and disabled INTx; this is not boot evidence. */
 fixture();m.root[1]|=0x405u;
 assert(!iwl8265_route_inspect(&io,&inventory,&card)&&!m.writes);
 assert(open(&r)&&r.result==IWL_ROUTE_ALREADY_OPEN&&!m.writes);
 fixture();inventory.total++;rejected(IWL_ROUTE_TOPOLOGY);
 fixture();m.root[0]=0x9d0f8086;inventory.devices[0].device=0x9d0f;rejected(IWL_ROUTE_ROOT_ID);
 fixture();m.root[1]&=~2u;rejected(IWL_ROUTE_MEM_OFF);
 fixture();m.ep[1]=UINT32_MAX;rejected(IWL_ROUTE_READ);
 fixture();m.ep[1]|=4;rejected(IWL_ROUTE_ENDPOINT_ON);
 fixture();m.ep[2]^=1;rejected(IWL_ROUTE_IDENTITY);
 fixture();m.root[0x90/4]=1;rejected(IWL_ROUTE_BAD_CAPS);
 fixture();m.root[0x84/4]=3;rejected(IWL_ROUTE_POWER_STATE);
 fixture();m.root[0x90/4]|=1u<<16;rejected(IWL_ROUTE_MSI);
 fixture();m.root[0x90/4]=0x80000011;rejected(IWL_ROUTE_MSIX);
 fixture();m.root[0x40/4]|=1u<<24;
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
 rejected(IWL_ROUTE_SLOT_STATUS);
#else
 rejected(IWL_ROUTE_SLOT);
#endif
 fixture();m.root[0x5c/4]=8;rejected(IWL_ROUTE_ROOT_EVENTS);
 fixture();m.root[0x50/4]|=1u<<27;rejected(IWL_ROUTE_LINK);
 fixture();m.root[0x3c/4]=1u<<8;rejected(IWL_ROUTE_INTX);
 fixture();m.root[6]|=1u<<16;rejected(IWL_ROUTE_BUS_RANGE);
 fixture();m.sibling=1;rejected(IWL_ROUTE_SIBLING);
 fixture();m.root[0x80/4]&=~255u;rejected(IWL_ROUTE_NO_PM);
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
 fixed_slot_fixture();
 const struct iwl8265_route_io readonly={&m,read,0};
 assert(!iwl8265_route_inspect(&readonly,&inventory,&card)&&!m.writes);
 assert(open(&r)&&r.fixed_slot&&r.result==IWL_ROUTE_OPENED&&m.writes==1);
 assert(iwl8265_route_ready(&r)&&iwl8265_route_close(&r,1)&&m.writes==2);
 assert(m.root[0x58/4]==0x004003c0u&&m.root[0x54/4]==(1u<<18));
 fixed_slot_fixture();m.root[0x54/4]|=0x40u;rejected(IWL_ROUTE_SLOT_HOTPLUG);
 fixed_slot_fixture();m.root[0x54/4]|=0x20u;rejected(IWL_ROUTE_SLOT_HOTPLUG);
 fixed_slot_fixture();m.root[0x54/4]|=2u;rejected(IWL_ROUTE_SLOT_HARDWARE);
 fixed_slot_fixture();m.root[0x54/4]|=1u<<17;rejected(IWL_ROUTE_SLOT_HARDWARE);
 fixed_slot_fixture();m.root[0x58/4]|=0x20u;rejected(IWL_ROUTE_SLOT_CONTROLS);
 fixed_slot_fixture();m.root[0x58/4]|=0x1000u;rejected(IWL_ROUTE_SLOT_CONTROLS);
 fixed_slot_fixture();m.root[0x58/4]&=~(1u<<22);rejected(IWL_ROUTE_SLOT_STATUS);
 fixed_slot_fixture();m.root[0x58/4]|=1u<<17;rejected(IWL_ROUTE_SLOT_STATUS);
 fixed_slot_fixture();m.sibling=1;rejected(IWL_ROUTE_SIBLING);
#ifndef VORAMNIA_8265_BRIDGE_IRQ_LAB
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;rejected(IWL_ROUTE_INTX);
#endif
 fixed_slot_fixture();m.root[0x5c/4]=8;rejected(IWL_ROUTE_ROOT_EVENTS);
 fixed_slot_fixture();m.root[2]++;rejected(IWL_ROUTE_SLOT);
 fixed_slot_fixture();m.root[0x54/4]=UINT32_MAX;rejected(IWL_ROUTE_READ);
 fixed_slot_fixture();m.root[0x58/4]|=0x108u<<16;
 assert(open(&r)&&iwl8265_route_ready(&r)&&iwl8265_route_close(&r,1)&&m.writes==2);
 fixed_slot_fixture();m.slot_changes_on_enable=1;
 assert(!open(&r)&&r.attempted&&r.result==IWL_ROUTE_CHANGED&&m.writes==1);
 assert(iwl8265_route_close(&r,1)&&m.writes==2);
 fixed_slot_fixture();assert(open(&r));m.root[0x58/4]^=1u<<22;
 assert(!iwl8265_route_ready(&r)&&r.result==IWL_ROUTE_CHANGED&&m.writes==1);
 assert(iwl8265_route_close(&r,1)&&m.writes==2);
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;
 assert(!iwl8265_route_inspect(&readonly,&inventory,&card)&&!m.writes);
 assert(open(&r)&&r.irq_attempted&&r.fixed_slot&&r.result==IWL_ROUTE_OPENED&&m.writes==2);
 assert(m.writes_to[0]==0x402&&m.writes_to[1]==0x406&&m.root[1]==0x02100406);
 assert(iwl8265_route_ready(&r)&&iwl8265_route_close(&r,1));
 assert(m.writes==4&&m.writes_to[2]==0x402&&m.writes_to[3]==2&&m.root[1]==0x02100002);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.root[1]|=1u<<19;rejected(IWL_ROUTE_IRQ_PENDING);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.ep[1]|=1u<<19;rejected(IWL_ROUTE_IRQ_PENDING);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.root[0x84/4]|=1u<<8;rejected(IWL_ROUTE_IRQ_POLICY);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.ep[1]&=~0x400u;
 assert(!iwl8265_route_inspect(&readonly,&inventory,&card)&&!m.writes);
 assert(!open(&r)&&r.detail==IWL_ROUTE_ENDPOINT_IRQ&&!m.writes);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.fail_write=1;
 assert(!open(&r)&&r.irq_attempted&&!r.attempted&&m.writes==1&&m.writes_to[0]==0x402);
 assert(iwl8265_route_close(&r,1)&&m.writes==2&&m.writes_to[1]==2);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;m.fail_write=2;
 assert(!open(&r)&&r.irq_attempted&&r.attempted&&m.writes==2);
 assert(iwl8265_route_close(&r,1)&&m.writes==4&&m.writes_to[2]==0x402&&m.writes_to[3]==2);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;assert(open(&r));
 assert(!iwl8265_route_close(&r,0)&&m.writes==3&&m.writes_to[2]==0x402);
 assert(r.result==IWL_ROUTE_RESTORE_UNCERTAIN&&m.root[1]==0x02100402);
 assert(!iwl8265_route_close(&r,1)&&m.writes==3); /* Cannot retry a sealed uncertain transition. */
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;assert(open(&r));m.ep[1]|=1u<<19;
 assert(!iwl8265_route_close(&r,1)&&m.writes==3&&m.writes_to[2]==0x402);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;assert(open(&r));m.root[0x90/4]|=1u<<16;
 assert(!iwl8265_route_ready(&r)&&!iwl8265_route_close(&r,1)&&m.writes==3);
 fixed_slot_fixture();m.root[0x3c/4]=1u<<8;assert(open(&r));m.sibling=1;
 assert(!iwl8265_route_close(&r,1)&&m.writes==2); /* Never write a newly shared route. */
 puts("PASS: staged legacy mask, forwarding, reverse restore, and mask quarantined after uncertain endpoint stop");
#endif
 puts("PASS: exact modeled ThinkPad fixed slot accepted; hot-plug, unsafe controls, faults and state changes refused");
#endif
 puts("PASS: exact route rejection codes without writes, including modeled ThinkPad bridge");
 puts("PASS: root port BME, actual single-card isolation, readback, IRQ/PM gating, and guarded restoration");
 return 0;
}
