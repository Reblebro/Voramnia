#include "iwl8265_fw.h"
/* Intel TLV wire constants as documented in iwlwifi fw/file.h.
 * No firmware or Linux code is linked with this parser. */
enum { HEADER=88, TLV_HEADER=8, SEC_RUNTIME=19, SEC_INIT=20, CPU_COUNT=27,
       FW_VERSION=36 };
static const uint32_t magic=0x0a4c5749u;
static const uint32_t cpu_separator=0xffffccccu, paging_separator=0xaaaabbbbu;
static uint32_t read32(const uint8_t*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
const struct pci_device *iwl8265_identify(const struct pci_inventory*inventory){
 if(!inventory||inventory->count>PCI_MAX||inventory->count!=inventory->total)return 0;
 const struct pci_device *match=0;
 for(unsigned i=0;i<inventory->count;i++){
  const struct pci_device*d=inventory->devices+i;
  if(d->vendor!=0x8086||d->device!=0x24fd||d->baseclass!=2||d->subclass!=0x80)continue;
  if(match)return 0; /* Do not guess among multiple matches. */
  match=d;
 }
 return match;
}
int iwl8265_parse(const void*data,size_t len,struct iwl8265_image*out){
 if(!out)return 0;
 out->used=out->api=out->cpus=0;
 if(!data||len<HEADER||len>IWL8265_LIMIT)return 0;
 const uint8_t*p=data;
 if(read32(p)!=0||read32(p+4)!=magic)return 0;
 unsigned count=0,cpus=0,api=0;
 unsigned region[2]={IWL8265_CPU1,IWL8265_CPU1};
 unsigned seen[2][3]={{0,0,0},{0,0,0}};
 for(size_t off=HEADER;off<len;){
  if(len-off<TLV_HEADER)goto reject;
  uint32_t type=read32(p+off),n=read32(p+off+4);
  off+=TLV_HEADER;
  if(n>len-off)goto reject;
  size_t padded=((size_t)n+3)&~(size_t)3;
  if(padded>len-off)goto reject;
  if(type==CPU_COUNT){
   if(cpus||n!=4||read32(p+off)!=2)goto reject;
   cpus=2;
  }else if(type==FW_VERSION){
   if(api||n!=12||read32(p+off)!=IWL8265_API)goto reject;
   api=IWL8265_API;
  }else if(type==SEC_RUNTIME||type==SEC_INIT){
   if(n<4)goto reject;
   const unsigned phase=type==SEC_INIT?IWL8265_INIT:IWL8265_RUNTIME;
   uint32_t dest=read32(p+off);
   const unsigned r=region[phase];
   if(dest==cpu_separator||dest==paging_separator){
    if(!seen[phase][r]||r!=(dest==cpu_separator?IWL8265_CPU1:IWL8265_CPU2))goto reject;
    region[phase]++;
   }else{
    if(n==4||count>=IWL8265_MAX_SECTIONS||n-4>UINT32_MAX-dest)goto reject;
    struct iwl8265_span*span=out->span+count++;
    span->raw_destination=dest;span->offset=(uint32_t)off+4;span->length=n-4;
    span->phase=phase;span->region=r;seen[phase][r]++;
   }
  }
  off+=padded;
 }
 if(cpus!=2||api!=IWL8265_API)goto reject;
 for(unsigned phase=0;phase<2;phase++)for(unsigned r=0;r<3;r++)if(!seen[phase][r])goto reject;
 out->used=count;out->cpus=cpus;out->api=api;
 return 1;
reject:
 return 0; /* Do not expose any partially parsed span as valid. */
}
