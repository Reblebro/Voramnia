#include "iwl8265_legacy_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned writes,waited,published,stay_busy,stuck_cfg;
static uint32_t table[0x2000/4];
static unsigned enabled(void){return (table[0x1c00/4]&0xc0000000u)!=0;}
static int read(void*ctx,uint32_t reg,uint32_t*out){
 (void)ctx;assert(reg==0x1c00||reg==0x1c44||reg==0x1bc4||reg==0x1bc0||reg==0x1bc8);
 *out=table[reg/4];return 1;
}
static int write(void*ctx,uint32_t reg,uint32_t value){
 (void)ctx;assert(!(reg&3)&&reg<sizeof table);
 if(reg==0x1c00){
  if(value){assert(published==1&&value==0x80801114&&!enabled());table[0x1c44/4]=0;}
  else {
   assert(!(table[0x1c44/4]&(1u<<24))||!enabled());
   if(!stuck_cfg)table[reg/4]=0;
   writes++;return 1;
  }
 }
 /* No ring pointer write may happen before RX is disabled and idle. */
 if(reg==0x1bc8&&value)assert(published==1&&writes==8&&value==IWL_RX_POST);
 else if(reg!=0x1c00){assert(!enabled());assert(table[0x1c44/4]&(1u<<24));}
 writes++;table[reg/4]=value;return 1;
}
static int wait(void*ctx,unsigned usec){
 (void)ctx;assert(usec==10);
 if(++waited==2&&!stay_busy&&!enabled())table[0x1c44/4]=1u<<24;
 return 1;
}
static int publish(void*ctx){(void)ctx;assert(writes==7);published++;return 1;}
static const struct iwl8265_rx_io ops={0,0x2000,read,write,wait,publish};
static void fixture(void){
 memset(table,0,sizeof table);table[0x1c44/4]=1u<<24;
 writes=waited=published=stay_busy=stuck_cfg=0;
}
static int bad_clock(void*c){
 (void)c;assert(writes==8&&published==1&&table[0x1c00/4]==0x80801114);
 return 0;
}
int main(void){
 struct iwl8265_rx_layout r={.descriptor_reg=0x180000,.status_reg=0x1800040,.posted=IWL_RX_POST};
 fixture();assert(iwl8265_legacy_rx_prime(&ops,&r)&&writes==7&&!published&&!table[0x1c00/4]);
 table[0x1bc4/4]^=1;assert(!iwl8265_legacy_rx_activate(&ops,&r,0)&&writes==7&&!published);
 fixture();assert(iwl8265_legacy_rx_prime(&ops,&r)&&!iwl8265_legacy_rx_activate(&ops,&r,bad_clock));
 assert(!table[0x1bc8/4]&&iwl8265_legacy_rx_stop(&ops));
 fixture();assert(iwl8265_legacy_rx_start(&ops,&r)&&writes==9&&table[0x1bc4/4]==r.descriptor_reg);
 assert(iwl8265_legacy_rx_stop(&ops)&&waited==2&&writes==10);
 fixture();assert(iwl8265_legacy_rx_start(&ops,&r));stay_busy=1;
 assert(!iwl8265_legacy_rx_stop(&ops)&&waited==100);
 /* A running or busy receiver is stopped first, never overwritten. */
 fixture();table[0x1c00/4]=0x80000000;table[0x1c44/4]=0;
 assert(iwl8265_legacy_rx_start(&ops,&r)&&writes==9&&table[0x1c00/4]==0x80801114);
 fixture();table[0x1c00/4]=0x40000000;table[0x1c44/4]=0;
 assert(iwl8265_legacy_rx_prime(&ops,&r)&&writes==7&&!enabled()&&waited==2);
 /* A stuck enable, or an engine that never reports idle, stops first. */
 fixture();table[0x1c00/4]=0x80000000;table[0x1c44/4]=0;stuck_cfg=1;
 assert(!iwl8265_legacy_rx_start(&ops,&r)&&writes==1&&enabled()&&!table[0x1bc4/4]);
 fixture();table[0x1c00/4]=0x80000000;table[0x1c44/4]=0;stay_busy=1;
 assert(!iwl8265_legacy_rx_start(&ops,&r)&&writes==1&&!table[0x1bc4/4]);
 fixture();r.status_reg++;assert(!iwl8265_legacy_rx_start(&ops,&r)&&!writes);
 puts("PASS: simulated legacy RX stop, pointer prime, exact status address, and bounded shutdown");
}
