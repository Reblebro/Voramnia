#include "iwl8265_scan_rx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t nv[IWL_NVM_LIMIT],fw[2432528],software[8],regulatory[0xa10],hardware[22],phy[8];
static uint8_t response[IWL_NVM_CHUNK+16],mcc[16+IWL_SCAN_BOARD_CHANNELS*4],beacon[80];
static struct iwl8265_fw_profile f={
 .command_queue=0,.nvm_version=3,.dqa=1,.lar=1,.umac_scan=1,.scan_channels=52,
 .scan_abi=7,.scan_config_abi=2,.adaptive_dwell=1
};
static struct iwl_nvm_reader r;
static struct iwl8265_scan_board b;
static struct iwl8265_scan_request req;
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){w16(p,v);w16(p+2,v>>16);}
static uint64_t bit(unsigned n){return 1ull<<n;}
static void get_nvm(void){
 assert(iwl8265_nvm_begin(&r,IWL8265_INIT,IWL8265_ALIVE_OK,&f,nv,sizeof nv));
 enum iwl_nvm_result received=IWL_NVM_IGNORE;
 unsigned issued=0;
 while(received!=IWL_NVM_COMPLETE){
  uint8_t cmd[IWL_NVM_WIRE];
  assert(++issued<12&&iwl8265_nvm_next(&r,cmd)&&cmd[0]==0x88&&!cmd[4]&&!cmd[5]);
  const uint8_t*src=NULL;
  unsigned full=0;
  switch(le16(cmd+6)){
  case 1: src=software;full=sizeof software;break;
  case 3: src=regulatory;full=sizeof regulatory;break;
  case 10: src=hardware;full=sizeof hardware;break;
  case 12: src=phy;full=sizeof phy;break;
  }
  const unsigned off=le16(cmd+8);
  unsigned take=off<full?full-off:0;
  if(take>le16(cmd+10))take=le16(cmd+10);
  memset(response,0,sizeof response);
  w16(response,12+take);memcpy(response+4,cmd,4);
  w16(response+8,off);w16(response+10,take);
  w16(response+12,le16(cmd+6));w16(response+14,take?0:1);
  if(take)memcpy(response+16,src+off,take);
  received=iwl8265_nvm_receive(&r,response,16+take);
  assert(received==IWL_NVM_ACCEPTED||received==IWL_NVM_COMPLETE);
 }
 assert(issued==7); /* regulatory section needs two real-size replies */
}
static void rx_cases(const struct iwl8265_scan_request*q,const uint8_t*beacon,size_t count){
 const unsigned phy=0,mpdu=128,terminal=192;
 uint8_t page[IWL_RX_PAGE]={0},only[IWL_RX_PAGE]={0};
 w32(page+phy,72);page[phy+4]=0xc0;page[phy+7]=0x80;
 w16(page+phy+8+20,1);w16(page+phy+8+22,1);
 w32(page+mpdu,(unsigned)(12+count));page[mpdu+4]=0xc1;page[mpdu+7]=0x80;
 w16(page+mpdu+8,(unsigned)count);
 memcpy(page+mpdu+12,beacon,count);
 w32(page+mpdu+12+count,3);w32(page+terminal,0x55550000u);
 memcpy(only,page+mpdu,sizeof(only)-mpdu);
 struct iwl8265_scan_rx rx={0};
 struct iwl8265_scan_survey survey;
 assert(iwl8265_scan_survey_start(&survey,q)&&iwl8265_scan_rx_begin(&rx,123,&survey));
 assert(!iwl8265_scan_rx_begin(&rx,124,&survey));
 assert(!iwl8265_scan_rx_page(&rx,123,&survey,only,sizeof only)&&!survey.count);
 assert(!iwl8265_scan_rx_page(&rx,124,&survey,page,sizeof page)&&!survey.count);
 assert(iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page)==1&&survey.count==1&&
        !memcmp(survey.entries[0].ssid,"Vora",4));
 assert(!iwl8265_scan_rx_page(&rx,123,&survey,only,sizeof only));
 page[mpdu+7]=0;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));page[mpdu+7]=0x80;
 page[mpdu+12+count]=2;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));
 page[mpdu+12+count]=1;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));
 page[mpdu+12+count]=3;
 page[mpdu+11]=0x20;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));page[mpdu+11]=0;
 page[phy+8+20]=0x81;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));
 page[phy+8+20]=1;
 page[phy+8+22]=6;assert(!iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page));page[phy+8+22]=1;
 w32(page+terminal,0x003f0008);
 assert(iwl8265_scan_rx_page(&rx,123,&survey,page,sizeof page)<0&&survey.phase==IWL_SCAN_DISCARDED&&!survey.count);
 puts("PASS: legacy receive PHY/MPDU association, FCS and overrun checks, and bounded local beacon delivery");
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*input=fopen(argv[1],"rb");
  assert(input&&fread(fw,1,sizeof fw,input)==sizeof fw&&fgetc(input)==EOF);fclose(input);
  assert(iwl8265_read_profile(fw,sizeof fw,&f)&&f.scan_abi==7&&f.scan_config_abi==2&&f.scan_channels==52&&
         f.adaptive_dwell&&!f.adaptive_dwell_v2&&!f.scan_ext_tail);
 }
 w32(software,0xe39);w32(phy+4,3);
 w16(regulatory+0xa0e,7);
 w16(regulatory,0x101);              /* channel 1 */
 w16(regulatory+2*5,0x109);          /* channel 6, capable of active scan, still forced passive */
 w16(regulatory+2*10,0x101);         /* channel 11 */
 w16(regulatory+2*13,0xffff);        /* erased channel 14 */
 w16(regulatory+2*14,0x101);         /* channel 36 */
 w16(regulatory+2*15,1);             /* no usable 20 MHz on channel 40 */
 get_nvm();
 assert(iwl8265_scan_board_read(&r,&b)&&b.nvm_version==0xe39&&b.lar&&b.bands==3&&
        b.rx20==(bit(0)|bit(5)|bit(10)|bit(14)));
 r.sections[1].begin++;
 assert(!iwl8265_scan_board_read(&r,&b)&&!b.rx20);
 r.sections[1].begin--;
 assert(iwl8265_scan_board_read(&r,&b));
 w32(software,0xa1d);w16(regulatory+0x98e,7);w32(phy+4,1);
 get_nvm();
 assert(iwl8265_scan_board_read(&r,&b)&&b.lar&&b.rx20==(bit(0)|bit(5)|bit(10)));
 w32(software,0xe39);w32(phy+4,3);
 get_nvm();assert(iwl8265_scan_board_read(&r,&b));

 mcc[4]='0';mcc[5]='0';w32(mcc+12,IWL_SCAN_BOARD_CHANNELS);
 const uint64_t platform=bit(0)|bit(10)|bit(14)|bit(15);
 w32(mcc+16,0x101);w32(mcc+16+4*5,0x101);w32(mcc+16+4*14,0x101);
 w32(mcc+16+4*15,0x101);w32(mcc+16+4*13,0xffff);
 uint64_t map=UINT64_MAX;
 assert(!iwl8265_scan_mcc_read(mcc,sizeof mcc-1,&map)&&!map);
 mcc[0]=6;assert(!iwl8265_scan_mcc_read(mcc,sizeof mcc,&map)&&!map);
 mcc[0]=0;
 assert(iwl8265_scan_mcc_read(mcc,sizeof mcc,&map)&&map==(bit(0)|bit(5)|bit(14)|bit(15)));
 for(unsigned i=1;i<=16;i<<=1)
  assert(!iwl8265_scan_build(&f,&b,IWL_SCAN_READY^i,map,platform,19,0,&req)&&!req.count);
 assert(!iwl8265_scan_build(&f,&b,IWL_SCAN_READY,map,0,19,0,&req)&&!req.count);
 assert(!iwl8265_scan_build(&f,&b,IWL_SCAN_READY,map,platform|bit(52),19,0,&req));
 f.scan_ext_tail=1;
 assert(!iwl8265_scan_build(&f,&b,IWL_SCAN_READY,map,platform,19,0,&req));
 f.scan_ext_tail=0;
 assert(iwl8265_scan_build(&f,&b,IWL_SCAN_READY,map,platform,19,0,&req));
 assert(req.count==2&&req.channels==(bit(0)|bit(14))&&req.uid==19);
 const unsigned tail=IWL_SCAN_V7_FIXED+IWL_SCAN_FW_SLOTS*IWL_SCAN_SLOT_BYTES;
 assert(IWL_SCAN_V7_BYTES==1684&&le32(req.bytes+4)==19&&le16(req.bytes+12)==0x200c&&
        req.bytes[45]==2&&req.bytes[52]==1&&req.bytes[60]==36&&req.bytes[tail+2]==1);
 for(unsigned i=IWL_SCAN_V7_FIXED;i<sizeof req.bytes;i++)
  if(i!=52&&i!=53&&i!=60&&i!=61&&i!=tail+2)assert(!req.bytes[i]);
 assert(req.bytes[53]==1&&req.bytes[61]==1); /* channel v1 uses byte 5 for iteration count */

 /* Received frame metadata says channel 1. The matching DS parameter
    and binary SSID reach a local picker; this code never prints them. */
 beacon[0]=0x80;beacon[16]=2;beacon[21]=1;w16(beacon+34,17);
 beacon[37]=4;memcpy(beacon+38,"Vora",4);
 beacon[42]=3;beacon[43]=1;beacon[44]=1;
 struct iwl8265_scan_beacon ap;
 assert(iwl8265_scan_read_beacon(&req,1,beacon,45,&ap)&&ap.ssid_len==4&&
        !memcmp(ap.ssid,"Vora",4)&&ap.privacy&&ap.channel==1);
 rx_cases(&req,beacon,45);
 assert(!iwl8265_scan_read_beacon(&req,6,beacon,45,&ap)&&!ap.ssid_len);
 assert(!iwl8265_scan_read_beacon(&req,1,beacon,44,&ap));
 beacon[44]=11;assert(!iwl8265_scan_read_beacon(&req,1,beacon,45,&ap));
 assert(iwl8265_scan_read_beacon(&req,36,beacon,42,&ap)&&ap.channel==36);
 beacon[42]=0;beacon[43]=0;
 assert(!iwl8265_scan_read_beacon(&req,36,beacon,44,&ap)); /* duplicate SSID */
 beacon[37]=0;assert(iwl8265_scan_read_beacon(&req,36,beacon,38,&ap)&&!ap.ssid_len);
 struct iwl8265_scan_survey survey;
 uint8_t complete[16]={0};
 assert(iwl8265_scan_survey_start(&survey,&req));
 assert(iwl8265_scan_survey_beacon(&survey,36,beacon,38)&&survey.count==1&&
        !survey.entries[0].ssid_len);
 beacon[37]=4;
 assert(iwl8265_scan_survey_beacon(&survey,36,beacon,42)&&survey.count==1&&
        survey.entries[0].ssid_len==4);
 beacon[37]=0;
 assert(iwl8265_scan_survey_beacon(&survey,36,beacon,38)&&survey.entries[0].ssid_len==4);
 for(unsigned j=1;j<IWL_SCAN_NETWORK_LIMIT;j++){
  beacon[20]=(uint8_t)j;
  assert(iwl8265_scan_survey_beacon(&survey,36,beacon,38));
 }
 beacon[20]=IWL_SCAN_NETWORK_LIMIT;
 assert(!iwl8265_scan_survey_beacon(&survey,36,beacon,38)&&survey.count==IWL_SCAN_NETWORK_LIMIT);
 w32(complete,req.uid+1);complete[6]=1;
 assert(iwl8265_scan_survey_complete(&survey,complete,sizeof complete)==0&&survey.phase==IWL_SCAN_PENDING);
 w32(complete,req.uid);
 assert(iwl8265_scan_survey_complete(&survey,complete,sizeof complete)==1&&survey.phase==IWL_SCAN_DONE);
 assert(!iwl8265_scan_survey_beacon(&survey,36,beacon,38)&&survey.count==IWL_SCAN_NETWORK_LIMIT);
 assert(iwl8265_scan_survey_start(&survey,&req)&&iwl8265_scan_survey_beacon(&survey,36,beacon,38));
 complete[6]=2;
 assert(iwl8265_scan_survey_complete(&survey,complete,sizeof complete)==-1&&
        survey.phase==IWL_SCAN_DISCARDED&&!survey.count&&!survey.entries[0].bssid[0]);
 puts("PASS: cached board data, MCC/platform intersection, one-shot passive UMAC v7 request, bounded local results and fresh completion");
}
