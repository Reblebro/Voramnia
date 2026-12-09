#include "iwl8265_fw_profile.h"
#include "iwl8265_upload.h"

/* file.h: the FLAGS and PHY_SKU records are distinct even though both
 * carry four-byte values. Never substitute API/firmware flags for RF SKU. */
enum { HEADER=88, FLAGS=18, DEFAULT_CALIB=22, PHY_SKU=23, API_BITS=29, CAPA=30, SCAN_CHANNELS=31,
       PAGING=32, CMD_VERSIONS=48, NVM_ACCESS=0x88, PHY_CFG=0x6a, TX_ANT=0x98, FW_PAGING=0x4f, SCAN_REQ=0x0d, SCAN_CFG=0x0c, LEGACY=0,
       DQA=1u<<12, LAR=1u<<1, UMAC_SCAN=1u<<2 };
static uint32_t le32(const uint8_t*p){
 return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}

uint32_t iwl8265_interface_value(uint32_t phy_sku,uint32_t rev){
 /* The fields are reordered by the hardware interface register. 8000
    family MAC/radio interface bits (sampling controls) stay clear. */
 return (rev&15u)|((phy_sku&3u)<<10)|(((phy_sku>>4)&3u)<<12)|(((phy_sku>>2)&3u)<<14);
}

int iwl8265_read_profile(const void*blob,size_t size,struct iwl8265_fw_profile*out){
 if(!out)return 0;
 *out=(struct iwl8265_fw_profile){0};
 if(!iwl8265_firmware_matches(blob,size))return 0;
 const uint8_t*p=blob;
 unsigned seen=0,nvm=0,scan=0,cfg=0,phy=0,ant=0,page=0,cal=0;uint32_t cap0=0,cap2=0,api0=0,api1=0;
 struct iwl8265_fw_profile f={0};
 for(size_t off=HEADER;off<size;){
  if(size-off<8)return 0;
  const uint32_t type=le32(p+off),n=le32(p+off+4);off+=8;
  if(n>size-off)return 0;
  const size_t step=((size_t)n+3u)&~(size_t)3;
  if(step>size-off)return 0;
  const uint8_t *v=p+off;
  unsigned flag=0;
  switch(type){
  case FLAGS:
   if(n!=4)return 0;
   flag=1;f.flags=le32(v);break;
  case PHY_SKU:
   if(n!=4)return 0;
   flag=2;f.phy_sku=le32(v);break;
  case DEFAULT_CALIB: {
   if(n!=12)return 0;
   const unsigned image=le32(v);
   if(image>2||(cal&(1u<<image)))return 0;
   cal|=1u<<image;
   /* Intel TLV image ids: runtime=0, INIT=1, WoWLAN=2.
      They are not the Voramnia upload phase enum. */
   if(image<2){
    struct iwl8265_calibration_trigger*t=image?&f.init_cal:&f.runtime_cal;
    t->flow=le32(v+4);t->event=le32(v+8);
   }
   break;
  }
  case PAGING:
   if(n!=4)return 0;
   flag=4;f.paging_bytes=le32(v);break;
  case SCAN_CHANNELS:
   if(n!=4)return 0;
   flag=8;f.scan_channels=le32(v);break;
  case API_BITS:
   if(n!=8||le32(v)>=4)return 0;
   if(le32(v)==1){flag=64;api1=le32(v+4);}
   if(!le32(v)){flag=128;api0=le32(v+4);}
   break;
  case CAPA:
   if(n!=8||le32(v)>=4)return 0;
   if(!le32(v)){flag=16;cap0=le32(v+4);}
   if(le32(v)==2){flag=256;cap2=le32(v+4);}
   break;
  case CMD_VERSIONS:
   if(!n||(n&3)||n>1024)return 0;
   flag=32;
   for(unsigned i=0;i<n;i+=4)if(v[i+1]==LEGACY){
    if(v[i]==NVM_ACCESS){
     if(++nvm!=1)return 0;
     f.nvm_version=v[i+2];
    }else if(v[i]==PHY_CFG){
     if(++phy!=1)return 0;
     f.phy_cfg_abi=v[i+2];
    }else if(v[i]==TX_ANT){
     if(++ant!=1)return 0;
     f.tx_ant_abi=v[i+2];
    }else if(v[i]==FW_PAGING){
     if(++page!=1)return 0;
     f.paging_abi=v[i+2];
    }else if(v[i]==SCAN_REQ){
     if(++scan!=1)return 0;
     f.scan_abi=v[i+2];
    }else if(v[i]==SCAN_CFG){
     if(++cfg!=1)return 0;
     f.scan_config_abi=v[i+2];
    }
   }
   break;
  }
  if(seen&flag)return 0;
  seen|=flag;off+=step;
 }
 if((seen&127u)!=127u||(cal&3u)!=3||phy!=1||ant!=1||page!=1||nvm!=1||f.nvm_version!=3||!f.phy_sku||!f.paging_bytes||
    (f.paging_bytes&4095)||!f.scan_channels||f.scan_channels>64||!(cap0&DQA))return 0;
 f.dqa=1;f.command_queue=0;
 f.lar=(cap0&LAR)!=0;f.lar_v3=(cap2&(1u<<9))!=0;
 f.mcc_current=((api0&(1u<<9))||(cap0&(1u<<29)))!=0;f.umac_scan=(cap0&UMAC_SCAN)!=0;
 f.adaptive_dwell=(api1&1u)!=0;           /* API bit 32 */
 f.adaptive_dwell_v2=(api1&(1u<<10))!=0; /* API bit 42 */
 f.scan_ext_tail=(api1&(1u<<26))!=0;     /* API bit 58 */
 if(f.umac_scan&&(!scan||!cfg))return 0;
 *out=f;return 1;
}
