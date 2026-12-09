#include "pcie_aer_read.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t reg[1024];
static unsigned reads,unavailable;
static int rd(void *ctx,unsigned at,uint32_t *v){
 assert(ctx==reg&&at>=0x100&&at<=0xffc&&!(at&3)&&++reads<=300);
 if(at==unavailable)return 0;
 *v=reg[at/4];return 1;
}
static void ready(void){
 memset(reg,0,sizeof reg);reads=unavailable=0;
 reg[0x100/4]=0x23010003;
 reg[0x230/4]=0x1c020003; /* The extended chain can go backward. */
 reg[0x1c0/4]=0x00010001;
}
int main(void){
 struct pcie_aer_capture endpoint={0},bridge={0};
 ready();
 reg[0x1c4/4]=0x20; /* An old Link Down flag is not a new observation. */
 assert(pcie_aer_read(rd,reg,&endpoint.phase[0]));
 reg[0x1c4/4]|=0x4000;
 assert(pcie_aer_read(rd,reg,&endpoint.phase[1]));
 reg[0x1c4/4]|=0x100000;reg[0x1d0/4]|=0x1000;
 assert(pcie_aer_read(rd,reg,&endpoint.phase[2]));
 endpoint.present=7;
 struct pcie_aer_delta a=pcie_aer_interval(&endpoint,PCIE_DMA_SETUP_INTERVAL);
 struct pcie_aer_delta b=pcie_aer_interval(&endpoint,PCIE_TRANSFER_INTERVAL);
 assert(a.valid&&a.classes==PCIE_NO_COMPLETION&&b.valid&&b.classes==(PCIE_REQUEST|PCIE_LINK));
 assert(!pcie_aer_interval(&bridge,PCIE_TRANSFER_INTERVAL).valid);
 bridge.phase[1]=endpoint.phase[1];bridge.phase[2]=endpoint.phase[1];bridge.present=6;
 b=pcie_aer_interval(&bridge,PCIE_TRANSFER_INTERVAL);
 assert(b.valid&&!b.classes&&!pcie_aer_interval(&bridge,PCIE_DMA_SETUP_INTERVAL).valid);
 assert(pcie_aer_setup_ok(&bridge.phase[1],&bridge.phase[2]));
 bridge.phase[2].correctable|=0x1000;
 assert(pcie_aer_setup_ok(&bridge.phase[1],&bridge.phase[2]));
 bridge.phase[2].uncorrectable|=0x100000; /* only upstream saw Unsupported Request */
 assert(!pcie_aer_setup_ok(&bridge.phase[1],&bridge.phase[2]));
 assert(!pcie_aer_setup_ok(&bridge.phase[1],0)); /* lost a previously readable view */
 assert(pcie_aer_setup_ok(0,0)); /* platform lacks AER; use required legacy checks */
 bridge.phase[2].uncorrectable=0;
 assert(!pcie_aer_setup_ok(&bridge.phase[1],&bridge.phase[2]));
 assert(!pcie_aer_interval(&bridge,PCIE_TRANSFER_INTERVAL).valid);
 ready();struct pcie_aer_status x;
 assert(pcie_aer_read(rd,reg,&x)&&x.location==0x1c0&&reads==5);
 reg[0x1c0/4]|=0x100u<<20;
 assert(!pcie_aer_read(rd,reg,&x)); /* cycle */
 ready();reg[0x230/4]=(reg[0x230/4]&~0xffffu)|1;
 assert(!pcie_aer_read(rd,reg,&x)); /* duplicate AER */
 ready();reg[0x1d0/4]=UINT32_MAX;
 assert(!pcie_aer_read(rd,reg,&x));
 ready();unavailable=0x1c4;
 assert(!pcie_aer_read(rd,reg,&x)); /* denied config access */
 ready();reg[0x1c0/4]|=0x1c4u<<20;reg[0x1c4/4]=0x00010003;
 assert(!pcie_aer_read(rd,reg,&x)); /* pointer into status space */
 ready();reg[0x100/4]=0xffc10001;
 assert(!pcie_aer_read(rd,reg,&x)); /* header fits, full AER does not */
 ready();reg[0x100/4]=0;
 assert(!pcie_aer_read(rd,reg,&x));
 assert(!pcie_prep_can_submit(0x61)&&!pcie_prep_can_submit(0x21)&&!pcie_prep_can_submit(0x41));
 assert(!pcie_prep_can_submit(3)&&!pcie_prep_can_submit(5)&&!pcie_prep_can_submit(9)&&!pcie_prep_can_submit(0x81));
 assert(pcie_prep_can_submit(0)&&pcie_prep_can_submit(1)&&pcie_prep_can_submit(0x11));
 assert(pcie_aer_fallback(0,0x61)==0x46&&pcie_aer_fallback(0x80,0x61)==0x46);
 assert(pcie_aer_fallback(0x82,0x61)==0x82&&pcie_aer_fallback(0,0)==0);
 assert(pcie_aer_fallback(0x80,1)==0x80&&pcie_aer_fallback(0,1)==0x40);
 puts("PASS: read-only AER classification, stale and malformed refusal, RX/transfer intervals, independent endpoint/bridge and safe startup gating");
 return 0;
}
