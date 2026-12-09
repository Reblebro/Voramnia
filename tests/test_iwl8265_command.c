#include "iwl8265_command.h"
#include "iwl8265_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SCD 0x804000u
#define DMA 0xf20000000ull
static _Alignas(4096) uint8_t arena[IWL_CMD_ARENA_BYTES];
static uint8_t result[IWL_NVM_LIMIT+1], alive[116], page[IWL_RX_PAGE], fw[2432528];
static struct iwl8265_fw_profile profile={.dqa=1,.nvm_version=3};
static struct iwl8265_command q;
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){w16(p,v);w16(p+2,v>>16);}
static uint32_t r16(const uint8_t*p){return p[0]|(uint32_t)p[1]<<8;}
static uint32_t r32(const uint8_t*p){return r16(p)|r16(p+2)<<16;}
static int begin(void){
 return iwl8265_command_begin(&q,IWL8265_INIT,&profile,alive,sizeof alive,SCD,
                             SCD-0x1000,SCD+0x1000,arena,sizeof arena,DMA,result,sizeof result);
}
static void packet(uint8_t*p,const uint8_t*cmd,unsigned n,unsigned status){
 w32(p,12+n);
 memcpy(p+4,cmd,4);
 w16(p+8,r16(cmd+8));w16(p+10,n);w16(p+12,r16(cmd+6));w16(p+14,status);
 memset(p+16,0x42,n);
}
static const uint8_t*stage(unsigned i,unsigned kind,unsigned off){
 assert(iwl8265_command_stage(&q)&&!iwl8265_command_stage(&q));
 const uint8_t*tfd=arena+i*IWL_CMD_TFD_BYTES;
 const uint8_t*cmd=arena+IWL_CMD_RING_BYTES+i*IWL_CMD_STRIDE;
 const uint64_t addr=(uint64_t)(r16(tfd+8)&15u)<<32|r32(tfd+4);
 assert(tfd[3]==1&&addr==DMA+(size_t)(cmd-arena)&&(r16(tfd+8)>>4)==IWL_NVM_WIRE);
 assert(cmd[0]==0x88&&!cmd[1]&&r16(cmd+2)==i&&!cmd[4]&&!cmd[5]&&
        r16(cmd+6)==kind&&r16(cmd+8)==off&&r16(cmd+10)==IWL_NVM_CHUNK);
 return cmd;
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*f=fopen(argv[1],"rb");assert(f&&fread(fw,1,sizeof fw,f)==sizeof fw&&fgetc(f)==EOF);
  fclose(f);
  assert(iwl8265_read_profile(fw,sizeof fw,&profile));
 }
 alive[0]=68;alive[4]=1;alive[7]=0x80;w16(alive+8,0xcafe);w32(alive+48,SCD+16);
 memset(arena,0xa5,sizeof arena);memset(result,0x5a,sizeof result);
 assert(!begin()&&q.state==IWL_CMD_FAILED&&arena[0]==0xa5);
 w32(alive+48,SCD);alive[10]=1;assert(!begin());alive[10]=0;
 assert(!iwl8265_command_begin(&q,IWL8265_INIT,&profile,alive,72,SCD,SCD-4,SCD+0x7ff,
                              arena,sizeof arena,DMA,result,sizeof result));
 assert(!iwl8265_command_begin(&q,IWL8265_INIT,&profile,alive,72,SCD,SCD-4,SCD+0x1000,
                              arena,sizeof arena,1ull<<36,result,sizeof result));
 assert(!iwl8265_command_begin(&q,IWL8265_INIT,&profile,alive,72,SCD,SCD-4,SCD+0x1000,
                              arena,sizeof arena,DMA,arena+4096,IWL_NVM_LIMIT));
 assert(begin()&&q.scheduler_sram==SCD&&q.ring_base_units==DMA>>8);
 unsigned kind[]={1,1,3,4,10,11,12},count[]={2048,0,104,0,22,0,32};
 uint32_t doorbell=UINT32_MAX;
 for(unsigned i=0;i<7;i++){
  const uint8_t*cmd=stage(i,kind[i],i==1?2048:0);
  memset(page,0,sizeof page);
  /* Unsolicited packet on the same page must not consume the reply. */
  w32(page,4);page[4]=0x68;page[7]=0x80;
  packet(page+64,cmd,count[i],count[i]?0:1);
  w32(page+64+((16u+count[i]+63u)&~63u),0x55550000);
  assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_IGNORE);
  assert(iwl8265_command_post(&q,&doorbell)&&doorbell==i+1&&!iwl8265_command_post(&q,&doorbell));
  if(i){
   page[70]=(uint8_t)(i-1);
   assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_IGNORE&&q.state==IWL_CMD_PENDING);
   page[70]=(uint8_t)i;
  }
  assert(iwl8265_command_rx_page(&q,page,sizeof page)==(i==6?IWL_NVM_COMPLETE:IWL_NVM_ACCEPTED));
  assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_IGNORE);
 }
 assert(q.state==IWL_CMD_DONE&&q.nvm.used==2206&&!iwl8265_command_stage(&q));
 for(size_t i=0;i<q.nvm.used;i++)assert(result[i]==0x42);
 for(size_t i=q.nvm.used;i<sizeof result;i++)assert(result[i]==0x5a);
 for(size_t i=7*IWL_CMD_TFD_BYTES;i<IWL_CMD_RING_BYTES;i++)assert(!arena[i]);
 assert(begin());stage(0,1,0);arena[4]^=1;
 assert(!iwl8265_command_post(&q,&doorbell)&&q.state==IWL_CMD_FAILED&&doorbell==7);
 assert(begin());stage(0,1,0);arena[IWL_CMD_RING_BYTES+4]=1; /* write opcode */
 assert(!iwl8265_command_post(&q,&doorbell)&&q.state==IWL_CMD_FAILED);
 assert(begin());stage(0,1,0);assert(iwl8265_command_post(&q,&doorbell));
 iwl8265_command_abort(&q);
 assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_IGNORE&&!iwl8265_command_stage(&q));
 alive[0]=112;
 assert(begin());stage(0,1,0);assert(iwl8265_command_post(&q,&doorbell));
 memset(page,0,sizeof page);w32(page,0x3fff);
 assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_ERROR&&q.state==IWL_CMD_FAILED);
 assert(begin());
 const uint8_t*cmd=stage(0,1,0);assert(iwl8265_command_post(&q,&doorbell));
 memset(page,0,sizeof page);packet(page,cmd,4,0); /* missing FH terminator */
 assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_ERROR&&!iwl8265_command_stage(&q));
 assert(begin());cmd=stage(0,1,0);assert(iwl8265_command_post(&q,&doorbell));
 memset(page,0,sizeof page);packet(page,cmd,4,0);page[2]=1; /* foreign RX queue */
 w32(page+64,0x55550000);
 assert(iwl8265_command_rx_page(&q,page,sizeof page)==IWL_NVM_ERROR&&!q.nvm.used);
 puts("PASS: API-36 INIT command ring, address units, seven NVM exchanges, replay and corruption rejection");
}
