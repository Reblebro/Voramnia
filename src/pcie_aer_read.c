#include "pcie_aer_read.h"

static int read32(pcie_config_read32 rd,void *ctx,unsigned p,uint32_t *v){
 return p>=0x100&&p<=0xffc&&!(p&3)&&rd(ctx,p,v)&&*v!=UINT32_MAX;
}

int pcie_aer_read(pcie_config_read32 rd,void *ctx,struct pcie_aer_status *out){
 if(!rd||!out)return 0;
 uint32_t seen[32]={0};
 unsigned p=0x100,aer=0;
 /* The extended capability chain can be out of order. Track every slot
    and refuse cycles, incidental zero headers and ambiguous AER entries. */
 for(unsigned n=0;p;n++){
  uint32_t h=0;
  if(n>=256||!read32(rd,ctx,p,&h)||!h||!(h&0xf0000u))return 0;
  const unsigned idx=p>>2;
  const uint32_t mask=1u<<(idx&31);
  if(seen[idx>>5]&mask)return 0;
  seen[idx>>5]|=mask;
  if((h&0xffffu)==1){
   if(aer||p>0xfecu)return 0;
   aer=p;
  }
  p=h>>20;
 }
 if(!aer)return 0;
 /* A capability pointer into the AER status registers is malformed. */
 for(unsigned p=aer+4;p<=aer+16;p+=4)
  if(seen[(p>>2)>>5]&(1u<<((p>>2)&31)))return 0;
 struct pcie_aer_status sample={.location=aer};
 if(!read32(rd,ctx,aer+4,&sample.uncorrectable)||
    !read32(rd,ctx,aer+16,&sample.correctable))return 0;
 *out=sample;
 return 1;
}

struct pcie_aer_delta pcie_aer_difference(const struct pcie_aer_status *before,
                                         const struct pcie_aer_status *after){
 struct pcie_aer_delta result={0};
 if(!before||!after||!before->location||before->location!=after->location)return result;
 /* The defined status bits are sticky unless a reset/clear intervened.
    Missing previously latched bits means the interval is inconclusive. */
 if((before->uncorrectable&~after->uncorrectable)||(before->correctable&~after->correctable))
  return result;
 const uint32_t u=after->uncorrectable&~before->uncorrectable;
 const uint32_t c=after->correctable&~before->correctable;
 const uint32_t u_link=0x00002030u, u_timeout=0x00004000u,
                u_abort=0x00008000u, u_packet=0x000d1000u,
                u_request=0x00300000u, u_internal=0x00400000u;
 const uint32_t c_link=0x00001101u, c_packet=0x000000c0u, c_internal=0x00004000u;
 result.valid=1;
 if((u&u_link)||(c&c_link))result.classes|=PCIE_LINK;
 if(u&u_timeout)result.classes|=PCIE_NO_COMPLETION;
 if(u&u_abort)result.classes|=PCIE_COMPLETION_ABORT;
 if((u&u_packet)||(c&c_packet))result.classes|=PCIE_BAD_PACKET;
 if(u&u_request)result.classes|=PCIE_REQUEST;
 if((u&u_internal)||(c&c_internal))result.classes|=PCIE_INTERNAL;
 if((u&~(u_link|u_timeout|u_abort|u_packet|u_request|u_internal))||
    (c&~(c_link|c_packet|c_internal)))result.classes|=PCIE_OTHER;
 return result;
}

struct pcie_aer_delta pcie_aer_interval(const struct pcie_aer_capture *samples,unsigned interval){
 if(!samples||interval>PCIE_TRANSFER_INTERVAL||
    (samples->present&(3u<<interval))!=(3u<<interval))return (struct pcie_aer_delta){0};
 return pcie_aer_difference(samples->phase+interval,samples->phase+interval+1);
}

int pcie_aer_setup_ok(const struct pcie_aer_status*base,const struct pcie_aer_status*now){
 if(!base||!base->location)return 1;
 if(!pcie_aer_difference(base,now).valid)return 0;
 return !(now->uncorrectable&~base->uncorrectable);
}

/* Prefer detailed AER unless it had no new latches but the paired endpoint
 * register did. A zero byte means unobserved, not an error-free interval. */
unsigned pcie_aer_fallback(unsigned ext,unsigned summary){
 if(!(summary&1u)||(ext&&((ext&127u)||summary==1)))return ext;
 return 0x40u|((summary>>4)&15u)|((summary&14u)?16u:0u);
}
int pcie_prep_can_submit(unsigned summary){
 return !(summary&1u)||!(summary&0x60u);
}
