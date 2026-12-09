#include "iwl8265_nvm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t memory[IWL_NVM_LIMIT+8],request[IWL_NVM_WIRE],response[IWL_NVM_CHUNK+16];
static uint8_t firmware[2432528];
static struct iwl8265_fw_profile profile={.command_queue=0,.dqa=1,.nvm_version=3};
static struct iwl_nvm_reader reader;
static unsigned read16(const uint8_t*p){return p[0]|p[1]<<8;}
static void write16(uint8_t*p,unsigned n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static int run_begin(void){
 memset(memory,0x5a,sizeof memory);
 return iwl8265_nvm_begin(&reader,IWL8265_INIT,IWL8265_ALIVE_OK,&profile,memory,IWL_NVM_LIMIT);
}
static void next(unsigned kind,unsigned offset){
 assert(iwl8265_nvm_next(&reader,request)&&!iwl8265_nvm_next(&reader,request));
 assert(request[0]==0x88&&!request[1]&&!request[4]&&!request[5]&&
        read16(request+2)==reader.sequence&&read16(request+6)==kind&&read16(request+8)==offset&&
        read16(request+10)==IWL_NVM_CHUNK);
}
static size_t reply(unsigned bytes,unsigned status){
 memset(response,0,sizeof response);
 write16(response,12+bytes);
 memcpy(response+4,request,4);
 write16(response+8,read16(request+8));
 write16(response+10,bytes);
 write16(response+12,read16(request+6));
 write16(response+14,status);
 memset(response+16,0x29,bytes);
 return bytes+16;
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*f=fopen(argv[1],"rb");assert(f&&fread(firmware,1,sizeof firmware,f)==sizeof firmware&&fgetc(f)==EOF);
  fclose(f);
  assert(iwl8265_read_profile(firmware,sizeof firmware,&profile)&&profile.scan_channels==52&&
         profile.paging_bytes==0x27000&&profile.lar&&profile.umac_scan);
  assert(profile.phy_sku==0x00330018&&profile.flags==0xfbfb4b7f);
  struct iwl8265_fw_profile invalid;
  firmware[42]^=1;
  assert(!iwl8265_read_profile(firmware,sizeof firmware,&invalid)&&!invalid.dqa);
 }
 assert(!iwl8265_nvm_begin(&reader,IWL8265_RUNTIME,IWL8265_ALIVE_OK,&profile,memory,IWL_NVM_LIMIT));
 assert(!iwl8265_nvm_begin(&reader,IWL8265_INIT,IWL8265_ALIVE_RADIO_BLOCKED,&profile,memory,IWL_NVM_LIMIT));
 assert(!iwl8265_nvm_begin(&reader,IWL8265_INIT,IWL8265_ALIVE_OK,&profile,memory,IWL_NVM_LIMIT-1));
 assert(run_begin());next(1,0);
 size_t n=reply(2048,0);
 response[6]^=1;assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_IGNORE&&reader.pending);
 response[6]^=1;
 response[7]|=0x80;assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_IGNORE&&reader.pending);
 response[7]&=0x7f;
 assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED&&reader.sections[0].length==2048);
 assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_IGNORE); /* replay once complete */
 next(1,2048);n=reply(0,1);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED);
 next(3,0);n=reply(104,0);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED);
 next(4,0);n=reply(0,1);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED);
 next(10,0);n=reply(22,0);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED);
 next(11,0);n=reply(0,1);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ACCEPTED);
 next(12,0);n=reply(32,0);assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_COMPLETE);
 assert(reader.complete&&!iwl8265_nvm_next(&reader,request));
 assert(reader.used==2048+104+22+32&&reader.sections[1].begin==2048&&reader.sections[5].begin==2174);
 for(size_t i=0;i<reader.used;i++)assert(memory[i]==0x29);
 for(size_t i=reader.used;i<sizeof memory;i++)assert(memory[i]==0x5a);
 for(unsigned which=0;which<6;which++){
  assert(run_begin());next(1,0);n=reply(32,0);
  switch(which){
   case 0: response[8]++;break;
   case 1: response[12]++;break;
   case 2: n--;break;
   case 3: n=reply(0,1);break; /* essential software section missing */
   case 4: response[5]++;break;
   case 5: write16(response+10,IWL_NVM_CHUNK+1);break;
  }
  assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_ERROR&&reader.failed&&!reader.used);
  assert(!iwl8265_nvm_next(&reader,request));
 }
 assert(run_begin());
 for(unsigned i=0;i<16;i++){
  next(1,2048*i);
  n=reply(2048,0);
  assert(iwl8265_nvm_receive(&reader,response,n)==(i<15?IWL_NVM_ACCEPTED:IWL_NVM_ERROR));
 }
 assert(reader.used==IWL_NVM_LIMIT&&!iwl8265_nvm_next(&reader,request));
 for(unsigned i=IWL_NVM_LIMIT;i<sizeof memory;i++)assert(memory[i]==0x5a);
 assert(run_begin());next(1,0);iwl8265_nvm_abort(&reader);n=reply(32,0);
 assert(iwl8265_nvm_receive(&reader,response,n)==IWL_NVM_IGNORE&&!reader.used&&reader.failed);
 puts("PASS: read-only API-36 NVM command, sequence and version, bounds, required sections, EOF and rejection");
 return 0;
}
