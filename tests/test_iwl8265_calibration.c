#include "iwl8265_calibration.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t fw[2432528];
static struct iwl8265_fw_profile f={
 .phy_sku=0x00330018,.paging_bytes=0x27000,.paging_abi=1,.scan_abi=7,.scan_config_abi=2,.adaptive_dwell=1,
 .scan_channels=52,.lar=1,.umac_scan=1,.phy_cfg_abi=1,.tx_ant_abi=1,
 .init_cal={0x1b8e00db,0},.runtime_cal={0x088e10db,0x0b02909b}
};
static struct iwl8265_scan_board board={.rx20=33,.lar=1,.tx_ant=1,.rx_ant=3};
static struct iwl8265_calibration c;
static struct iwl_cal_command cmd;
static struct iwl8265_scan_request scan;
static const uint64_t adapter=0x8265;
static struct iwl8265_pager pager;
static _Alignas(IWL_PG_BLOCK) uint8_t page[IWL_PG_WINDOWS][IWL_PG_BLOCK];
static struct iwl_pg_dma map[IWL_PG_WINDOWS];
static uint8_t paging[IWL_PG_CMD_BYTES];
static const unsigned scan_flags=IWL_SCAN_READY&~IWL_SCAN_CALIBRATED;
static unsigned le16(const uint8_t*p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t le32(const uint8_t*p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static void w16(uint8_t*p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void verify_paging(void){
 const uint64_t dma=0xf20000000ull;
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++)
  map[i]=(struct iwl_pg_dma){page[i],dma+i*IWL_PG_BLOCK,i?IWL_PG_BLOCK:IWL_PG_PAGE};
 memset(page,0xa5,sizeof page);
 map[1].bus=dma;
 assert(!iwl8265_paging_prepare(&pager,fw,sizeof fw,&f,map,adapter,8)&&page[0][0]==0xa5);
 map[1].bus=dma+IWL_PG_BLOCK;
 assert(iwl8265_paging_prepare(&pager,fw,sizeof fw,&f,map,adapter,8));
 assert(!memcmp(page[0],fw+0x9b854,0x298)&&page[0][0x298]==0);
 for(unsigned i=1;i<IWL_PG_WINDOWS;i++)
  assert(!memcmp(page[i],fw+0x9baf8+(i-1)*IWL_PG_BLOCK,i==5?7*IWL_PG_PAGE:IWL_PG_BLOCK));
 assert(page[5][7*IWL_PG_PAGE]==0&&page[5][IWL_PG_BLOCK-1]==0);
 assert(!iwl8265_paging_payload(&pager,adapter,7,1,paging)&&
        !iwl8265_paging_payload(&pager,adapter,8,0,paging));
 page[5][IWL_PG_BLOCK-1]=1;assert(!iwl8265_paging_payload(&pager,adapter,8,1,paging));
 assert(!iwl8265_paging_ack(&pager,adapter,8,1));
 assert(iwl8265_paging_prepare(&pager,fw,sizeof fw,&f,map,adapter,8));
 fw[0x9baf8]^=4;assert(!iwl8265_paging_payload(&pager,adapter,8,1,paging));
 fw[0x9baf8]^=4;
 assert(iwl8265_paging_prepare(&pager,fw,sizeof fw,&f,map,adapter,8));
 assert(iwl8265_paging_payload(&pager,adapter,8,1,paging)&&pager.phase==IWL_PG_PENDING);
 assert(le32(paging)==0x307&&le32(paging+4)==15&&le32(paging+8)==5);
 for(unsigned i=0;i<IWL_PG_WINDOWS;i++)assert(le32(paging+12+4*i)==map[i].bus>>12);
 for(unsigned i=12+IWL_PG_WINDOWS*4;i<sizeof paging;i++)assert(!paging[i]);
 assert(!iwl8265_paging_ready(&pager,adapter,8)&&!iwl8265_paging_ack(&pager,adapter,7,1));
}
static void next(unsigned opcode,unsigned len){
 assert(iwl8265_cal_next(&c,&cmd)&&cmd.opcode==opcode&&cmd.bytes==len);
 assert(!iwl8265_cal_next(&c,&cmd)); /* exactly one outstanding */
}
static int note(unsigned type,unsigned group,unsigned pattern){
 uint8_t payload[12]={0};
 w16(payload,type);w16(payload+2,8);w16(payload+4,group);
 memset(payload+6,(int)pattern,6);
 return iwl8265_cal_note(&c,7,0x6b,payload,sizeof payload);
}
static void begin(int ack_phy){
 assert(iwl8265_cal_init(&c,&f,&board,adapter,7,IWL_CAL_INIT_OK));
 next(0x98,4);assert(le32(cmd.payload)==1);
 assert(iwl8265_cal_ack(&c,7,cmd.ticket,1));
 assert(!note(1,0,0x11)); /* nothing until config request is staged */
 next(0x6a,12);assert(le32(cmd.payload)==0x00310018&&le32(cmd.payload+4)==0x1b8e00db&&
                      le32(cmd.payload+8)==0);
 if(ack_phy)assert(iwl8265_cal_ack(&c,7,cmd.ticket,1));
}
static void records(void){
 uint8_t stale[4]={0};
 assert(!iwl8265_cal_note(&c,6,0x6b,stale,sizeof stale));
 /* Highest channel-group index comes first, firmware-order is not
    host replay order. Duplicate of an identical packet is harmless. */
 assert(note(1,0,0x11)==1&&note(2,0,0x22)==1&&note(4,1,0x41)==1&&note(4,0,0x40)==1&&
        note(5,1,0x51)==1&&note(5,0,0x50)==1&&note(1,0,0x11)==1);
}
int main(int argc,char**argv){
 if(argc==2){
  FILE*input=fopen(argv[1],"rb");
  assert(input&&fread(fw,1,sizeof fw,input)==sizeof fw&&fgetc(input)==EOF);fclose(input);
  assert(iwl8265_read_profile(fw,sizeof fw,&f)&&f.phy_cfg_abi==1&&f.tx_ant_abi==1&&
         f.init_cal.flow==0x1b8e00db&&f.init_cal.event==0&&
         f.runtime_cal.flow==0x088e10db&&f.runtime_cal.event==0x0b02909b&&f.paging_abi==1);
  verify_paging();
 }else pager=(struct iwl8265_pager){.phase=IWL_PG_PENDING,.adapter=adapter,.epoch=8};

 assert(!iwl8265_cal_init(&c,&f,&board,adapter,7,IWL_CAL_INIT_OK^IWL_CAL_INIT_RF));
 begin(0);records();
 assert(!iwl8265_cal_ack(&c,6,cmd.ticket,1)&&c.pending);
 assert(iwl8265_cal_note(&c,7,4,0,0)==1&&c.phase==IWL_CAL_COLLECT);
 assert(!iwl8265_cal_runtime(&c,&pager,adapter,8,IWL_CAL_RUNTIME_OK));
 assert(iwl8265_cal_ack(&c,7,cmd.ticket,1)&&c.phase==IWL_CAL_SEALED&&c.used==48);
 assert(!iwl8265_cal_runtime(&c,&pager,adapter+1,8,IWL_CAL_RUNTIME_OK));
 assert(!iwl8265_cal_runtime(&c,&pager,adapter,7,IWL_CAL_RUNTIME_OK));
 assert(!iwl8265_cal_runtime(&c,&pager,adapter,8,IWL_CAL_RUNTIME_OK));
 assert(iwl8265_paging_ack(&pager,adapter,8,1));
 assert(!iwl8265_cal_runtime(&c,&pager,adapter,8,IWL_CAL_RUNTIME_OK^IWL_CAL_RUNTIME_RF));
 assert(iwl8265_cal_runtime(&c,&pager,adapter,8,IWL_CAL_RUNTIME_OK));
 assert(!iwl8265_cal_scan(&c,adapter,8,&f,&board,scan_flags,33,33,4,0,&scan));
 next(0x98,4);assert(iwl8265_cal_ack(&c,8,cmd.ticket,1));
 const unsigned type[]={1,2,4,4,5,5},group[]={0,0,0,1,0,1},fill[]={0x11,0x22,0x40,0x41,0x50,0x51};
 for(unsigned i=0;i<6;i++){
  next(0x6c,12);
  assert(le16(cmd.payload)==type[i]&&le16(cmd.payload+2)==8&&
         le16(cmd.payload+4)==group[i]&&cmd.payload[11]==fill[i]);
  assert(!iwl8265_cal_ack(&c,7,cmd.ticket,1)&&!iwl8265_cal_ack(&c,8,cmd.ticket-1,1));
  assert(iwl8265_cal_ack(&c,8,cmd.ticket,1));
 }
 next(0x6a,12);
 assert(le32(cmd.payload)==0x00310018&&le32(cmd.payload+4)==0x088e10db&&
        le32(cmd.payload+8)==0x0b02909b);
 assert(!iwl8265_cal_scan(&c,adapter,8,&f,&board,scan_flags,33,33,4,0,&scan));
 assert(iwl8265_cal_ack(&c,8,cmd.ticket,1)&&c.phase==IWL_CAL_READY);
 assert(!iwl8265_cal_scan(&c,adapter,7,&f,&board,scan_flags,33,33,4,0,&scan));
 assert(iwl8265_cal_scan(&c,adapter,8,&f,&board,scan_flags,33,33,4,0,&scan)&&scan.count==2);
 begin(1);assert(note(1,0,0x11)==1&&note(1,0,0x22)==-1&&c.phase==IWL_CAL_FAILED&&!c.used);
 begin(1);assert(note(4,1,0x41)==1&&note(4,2,0x42)==-1&&c.phase==IWL_CAL_FAILED);
 begin(1);assert(note(1,0,0x11)==1&&iwl8265_cal_note(&c,7,4,0,0)==-1&&!c.used);
 begin(1);records();assert(iwl8265_cal_note(&c,7,4,0,0)==1);
 assert(iwl8265_cal_runtime(&c,&pager,adapter,8,IWL_CAL_RUNTIME_OK));next(0x98,4);
 assert(!iwl8265_cal_ack(&c,8,cmd.ticket,0)&&c.phase==IWL_CAL_FAILED&&!c.used);
 puts("PASS: pinned PHY defaults, bounded INIT records, firmware paging, runtime replay and passive scan gate");
}
