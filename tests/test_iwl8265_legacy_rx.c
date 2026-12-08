#include "iwl8265_legacy_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned writes,waited,published,stay_busy;
static uint32_t table[0x2000/4];
static int read(void*ctx,uint32_t reg,uint32_t*out){
 (void)ctx;assert(reg==0x1c00||reg==0x1c44);
 *out=table[reg/4];return 1;
}
static int write(void*ctx,uint32_t reg,uint32_t value){
 (void)ctx;assert(!(reg&3)&&reg<sizeof table);
 if(reg==0x1c00&&value){assert(published==1&&value==0x80800114);table[0x1c44/4]=0;}
 if(reg==0x1bc8&&value){assert(published==1&&writes==7&&value==248);}
 writes++;table[reg/4]=value;return 1;
}
static int wait(void*ctx,unsigned usec){
 (void)ctx;assert(usec==10);
 if(++waited==2&&!stay_busy)table[0x1c44/4]=1u<<24;
 return 1;
}
static int publish(void*ctx){(void)ctx;assert(writes==6);published++;return 1;}
static const struct iwl8265_rx_io ops={0,0x2000,read,write,wait,publish};
static void fixture(void){
 memset(table,0,sizeof table);table[0x1c44/4]=1u<<24;writes=waited=published=stay_busy=0;
}
int main(void){
 struct iwl8265_rx_layout r={.descriptor_reg=0x180000,.status_reg=0x1800040,.posted=248};
 fixture();assert(iwl8265_legacy_rx_start(&ops,&r)&&writes==8&&table[0x1bc4/4]==r.descriptor_reg);
 assert(iwl8265_legacy_rx_stop(&ops)&&waited==2&&writes==9);
 fixture();assert(iwl8265_legacy_rx_start(&ops,&r));stay_busy=1;
 assert(!iwl8265_legacy_rx_stop(&ops)&&waited==100);
 fixture();table[0x1c00/4]=0x80000000;assert(!iwl8265_legacy_rx_start(&ops,&r)&&!writes);
 fixture();r.status_reg++;assert(!iwl8265_legacy_rx_start(&ops,&r)&&!writes);
 puts("PASS: simulated legacy RX ordering, exact status address, and bounded shutdown");
}
