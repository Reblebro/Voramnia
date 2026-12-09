#include "iwl8265_route.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct mock {
 uint32_t root[64],ep[64];
 unsigned sibling,changed,writes,fail_after_write,bad_link;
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
 assert(ctx==&m&&d->bus==0&&d->slot==0x1c&&!d->function&&(from^to)==4);
 assert((uint16_t)m.root[1]==from);
 m.writes++;
 m.root[1]=(m.root[1]&0xffff0000u)|to;
 return !m.fail_after_write||m.writes>1;
}
static const struct iwl8265_route_io io={&m,read,change};
static void fixture(void){
 memset(&m,0,sizeof m);
 memset(&inventory,0,sizeof inventory);
 inventory.count=inventory.total=2;
 inventory.devices[0]=(struct pci_device){.slot=0x1c,.baseclass=6,.subclass=4,.vendor=0x8086,.device=0x9d14};
 inventory.devices[1]=(struct pci_device){.bus=2,.baseclass=2,.subclass=0x80,.vendor=0x8086,.device=0x24fd};
 m.root[0]=0x9d148086;
 m.root[1]=0x02100002u; /* Both MSE and W1C/status next to the command word. */
 m.root[2]=0x060400f1;m.root[3]=0x10000;
 m.root[6]=0x020200;m.root[0x34/4]=0x40;
 m.root[0x40/4]=0x00425810; /* Gen2 PCIe root port capability, not Hot Plug slot. */
 m.root[0x50/4]=0x00110000; /* Link speed Gen1, width x1, no training. */
 m.root[0x58/4]=0x00006801; /* D0 power management. */
 m.root[0x68/4]=5;          /* MSI off. */
 m.ep[0]=card.id;m.ep[1]=0x00100402;m.ep[2]=card.classrev;
}
static int open(struct iwl8265_route*r){
 *r=(struct iwl8265_route){0};
 return iwl8265_route_open(r,&io,&inventory,&card);
}
int main(void){
 struct iwl8265_route r;
 fixture();
 assert(open(&r)&&r.result==IWL_ROUTE_OPENED&&m.root[1]==0x02100006&&m.writes==1);
 assert(iwl8265_route_ready(&r)&&iwl8265_route_close(&r)&&m.root[1]==0x02100002&&m.writes==2);
 assert(iwl8265_route_close(&r)&&!iwl8265_route_ready(&r)&&m.writes==2);
 fixture();m.root[1]|=4;m.sibling=1;
 assert(open(&r)&&r.result==IWL_ROUTE_ALREADY_OPEN&&iwl8265_route_close(&r)&&!m.writes&&m.root[1]==0x02100006);
 fixture();m.sibling=1;assert(!open(&r)&&r.result==IWL_ROUTE_REFUSED&&!m.writes);
 fixture();m.root[6]|=1u<<16;assert(!open(&r)&&!m.writes); /* subordinate range shares other buses */
 fixture();m.ep[1]|=4;assert(!open(&r)&&!m.writes); /* endpoint must be quiescent first */
 fixture();m.root[0x68/4]|=1u<<16;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x68/4]=0x80000011;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x5c/4]=8;assert(!open(&r)&&!m.writes); /* PME interrupt armed */
 fixture();m.root[0x3c/4]=1u<<8;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x40/4]|=1u<<24;assert(!open(&r)&&!m.writes);
 fixture();m.root[0x50/4]|=1u<<27;assert(!open(&r)&&!m.writes); /* training */
 fixture();m.root[0x5c/4]=3; /* also D3 on PMCSR */
 assert(!open(&r)&&!m.writes);
 fixture();m.fail_after_write=1;
 assert(!open(&r)&&m.writes==1&&r.attempted&&r.result==IWL_ROUTE_CHANGED);
 assert(iwl8265_route_close(&r)&&m.writes==2&&m.root[1]==0x02100002);
 fixture();assert(open(&r));m.root[1]|=8u;
 assert(!iwl8265_route_ready(&r)&&r.result==IWL_ROUTE_CHANGED&&!iwl8265_route_close(&r)&&m.writes==1);
 fixture();assert(open(&r));m.sibling=1;
 assert(!iwl8265_route_close(&r)&&r.result==IWL_ROUTE_RESTORE_UNCERTAIN&&m.writes==1);
 puts("PASS: root port BME, actual single-card isolation, readback, IRQ/PM gating, and guarded restoration");
 return 0;
}
