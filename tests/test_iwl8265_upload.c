#include "iwl8265_upload.h"
#include <assert.h>
#include <stdio.h>
static unsigned char blob[IWL8265_LIMIT];
static void fixture(size_t size,unsigned phase,unsigned limit){
 struct iwl8265_upload u;
 assert(iwl8265_upload_begin(&u,blob,size,phase,limit));
 struct iwl8265_chunk chunk;unsigned counts[2]={0,0},sections[2]={0,0},extended=0;
 size_t expected=0,bytes=0;
 for(unsigned i=0;i<u.image.used;i++)
  if(u.image.span[i].phase==phase&&u.image.span[i].region!=IWL8265_PAGING)expected+=u.image.span[i].length;
 uint32_t ticket=1;int r;
 while((r=iwl8265_upload_next(&u,&chunk))==1){
  struct iwl8265_fh_write w[IWL8265_FH_WRITES];
  assert(chunk.ticket==ticket++&&chunk.source+chunk.length<=size&&chunk.length<=limit);
  assert(chunk.cpu==1||chunk.cpu==2);
  if(chunk.cpu==1)assert(!counts[1]);
  counts[chunk.cpu-1]++;
  sections[chunk.cpu-1]+=chunk.section_done;
  extended+=chunk.extended;
  bytes+=chunk.length;
  assert(iwl8265_upload_next(&u,&chunk)==-1);
  assert(!iwl8265_upload_complete(&u,chunk.ticket+1,1));
  assert(iwl8265_upload_fh(&chunk,0x40000abc0ULL,w)&&w[1].value==chunk.destination);
  assert(iwl8265_upload_complete(&u,chunk.ticket,1));
 }
 assert(r==0&&counts[0]&&counts[1]&&extended&&bytes==expected);
 assert(sections[0]==(phase==IWL8265_INIT?5u:4u)&&sections[1]==4);
 printf("PASS: phase %u, %u+%u chunks (max %u), %u extended, %zu non-paging bytes\n",
        phase,counts[0],counts[1],limit,extended,bytes);
 assert(iwl8265_upload_begin(&u,blob,size,phase,limit));
 assert(iwl8265_upload_next(&u,&chunk)==1&&!iwl8265_upload_complete(&u,chunk.ticket,0));
 assert(iwl8265_upload_next(&u,&chunk)==-1);
}
static void alive_fixtures(void){
 unsigned char packet[116]={0};
 packet[0]=68;packet[4]=1;packet[7]=0x80;packet[8]=0xFE;packet[9]=0xCA;
 assert(iwl8265_rx_alive(packet,72)==IWL8265_ALIVE_OK);
 for(size_t short_buffer=0;short_buffer<72;short_buffer++)
  assert(!iwl8265_rx_alive(packet,short_buffer));
 packet[0]=112;
 assert(iwl8265_rx_alive(packet,sizeof packet)==IWL8265_ALIVE_OK);
 assert(!iwl8265_rx_alive(packet,sizeof packet-1));
 packet[10]=1;
 assert(iwl8265_rx_alive(packet,sizeof packet)==IWL8265_ALIVE_RADIO_BLOCKED);
 packet[7]=0;assert(!iwl8265_rx_alive(packet,sizeof packet));packet[7]=0x80;
 packet[5]=1;assert(!iwl8265_rx_alive(packet,sizeof packet));packet[5]=0;
 packet[8]=0xad;packet[9]=0xde;
 assert(iwl8265_rx_alive(packet,sizeof packet)==IWL8265_ALIVE_ERROR);
 packet[0]=128;assert(!iwl8265_rx_alive(packet,sizeof packet));
 puts("PASS: bounded initial 8265 firmware ALIVE, blocked radio, wrong command and truncation");
}
int main(int argc,char**argv){
 alive_fixtures();
 struct iwl8265_upload bad;
 struct iwl8265_fh_write w[IWL8265_FH_WRITES];
 struct iwl8265_chunk c={.destination=0x40000,.length=0x1000,.cpu=1,.ticket=1,.extended=1};
 assert(!iwl8265_upload_begin(&bad,blob,2432528,IWL8265_INIT,4096));
 assert(!iwl8265_upload_begin(&bad,blob,2432528,IWL8265_INIT,123));
 assert(iwl8265_upload_next(&bad,&c)==-1);
 assert(iwl8265_upload_fh(&c,0x40000abc0ULL,w));
 assert(w[0].reg==0x1e20&&w[0].value==0);
 assert(w[1].reg==0x19c8&&w[1].value==0x40000);
 assert(w[2].reg==0x1948&&w[2].value==0xabc0);
 assert(w[3].reg==0x194c&&w[3].value==0x40001000);
 assert(w[4].reg==0x1e28&&w[4].value==0x00101003);
 assert(w[5].reg==0x1e20&&w[5].value==0x80100000);
 assert(!iwl8265_upload_fh(&c,0xffffffffcULL,w));
 assert(!iwl8265_upload_fh(&c,7,w));
 c.destination=0x57ffc;assert(!iwl8265_upload_fh(&c,0x1000,w));
 c.destination=0x3fffc;c.extended=0;assert(!iwl8265_upload_fh(&c,0x1000,w));
 puts("PASS: 8265 service command layout, pinned image rejection, DMA range and SRAM window guards");
 if(argc==2){
  FILE*f=fopen(argv[1],"rb");assert(f);size_t n=fread(blob,1,sizeof blob,f);
  assert(fgetc(f)==EOF);fclose(f);
  for(unsigned p=0;p<2;p++){fixture(n,p,4096);fixture(n,p,IWL8265_CHUNK_MAX);}
  blob[123]^=1;
  assert(!iwl8265_upload_begin(&bad,blob,n,IWL8265_INIT,4096));
  puts("PASS: one-byte firmware modification rejected before planning.");
 }
}
