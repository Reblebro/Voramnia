#include "wifi_net.h"

enum { IPV4_MIN=20, UDP_MIN=8, ICMP_MIN=8, TCP_MIN=20 };
static unsigned be16(const uint8_t*p){return ((unsigned)p[0]<<8)|p[1];}
static void w16be(uint8_t*p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static uint32_t be32(const uint8_t*p){
 return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static void w32be(uint8_t*p,uint32_t v){
 p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}
static void copy(uint8_t*d,const uint8_t*s,size_t n){
 for(size_t i=0;i<n;i++)d[i]=s[i];
}
uint16_t wifi_net_checksum(const void*data,size_t n){
 const uint8_t*p=data;
 uint32_t sum=0;
 for(size_t i=0;i+1<n;i+=2)sum+=(uint32_t)p[i]<<8|p[i+1];
 if(n&1)sum+=(uint32_t)p[n-1]<<8;
 while(sum>>16)sum=(sum&0xffffu)+(sum>>16);
 return (uint16_t)~sum;
}
static uint16_t transport_checksum(uint32_t src,uint32_t dst,unsigned protocol,const uint8_t*seg,size_t n){
 uint32_t sum=0;
 sum+=(src>>16)&0xffffu;sum+=src&0xffffu;
 sum+=(dst>>16)&0xffffu;sum+=dst&0xffffu;
 sum+=protocol;sum+=(uint32_t)n;
 for(size_t i=0;i+1<n;i+=2)sum+=(uint32_t)seg[i]<<8|seg[i+1];
 if(n&1)sum+=(uint32_t)seg[n-1]<<8;
 while(sum>>16)sum=(sum&0xffffu)+(sum>>16);
 return (uint16_t)~sum;
}
static uint16_t udp_checksum(uint32_t src,uint32_t dst,const uint8_t*udp,size_t n){
 return transport_checksum(src,dst,17,udp,n);
}
int wifi_net_udp4_build(uint8_t*out,size_t cap,uint16_t id,uint32_t src,uint32_t dst,
                        uint16_t sport,uint16_t dport,const void*payload,size_t len){
 if(!out||(!payload&&len)||len>1500-28||cap<28+len)return 0;
 const size_t total=20+8+len;
 for(unsigned i=0;i<20;i++)out[i]=0;
 out[0]=0x45;out[2]=(uint8_t)(total>>8);out[3]=(uint8_t)total;
 w16be(out+4,id);w16be(out+6,0x4000); /* don't fragment */
 out[8]=64;out[9]=17;
 w32be(out+12,src);w32be(out+16,dst);
 w16be(out+10,wifi_net_checksum(out,20));
 uint8_t*u=out+20;
 w16be(u,sport);w16be(u+2,dport);w16be(u+4,(unsigned)(8+len));
 if(len)copy(u+8,payload,len);
 w16be(u+6,0);
 const uint16_t ucheck=udp_checksum(src,dst,u,8+len);
 w16be(u+6,ucheck?ucheck:0xffffu);
 return (int)total;
}
int wifi_net_udp4_parse(const void*data,size_t len,uint32_t*src,uint32_t*dst,
                        uint16_t*sport,uint16_t*dport,const uint8_t**payload,size_t*plen){
 if(!data||!src||!dst||!sport||!dport||!payload||!plen||len<IPV4_MIN+UDP_MIN)return 0;
 const uint8_t*p=data;
 if((p[0]>>4)!=4)return 0;
 const size_t ihl=(size_t)(p[0]&15u)*4;
 if(ihl<20||ihl>len)return 0;
 const size_t total=be16(p+2);
 if(total<ihl+UDP_MIN||total>len)return 0;
 if(wifi_net_checksum(p,ihl)!=0)return 0;
 if(be16(p+6)&0x3fffu)return 0; /* no fragments */
 if(p[9]!=17)return 0;
 const uint8_t*u=p+ihl;
 const size_t ulen=be16(u+4);
 if(ulen<UDP_MIN||ulen>total-ihl)return 0;
 const uint16_t got=be16(u+6);
 /* A nonzero checksum must sum to zero over the real pseudo header and
    packet. Zero means no checksum in IPv4 UDP, which is still accepted. */
 if(got&&udp_checksum(be32(p+12),be32(p+16),u,ulen)!=0)return 0;
 *src=be32(p+12);*dst=be32(p+16);
 *sport=(uint16_t)be16(u);*dport=(uint16_t)be16(u+2);
 *payload=u+8;*plen=ulen-8;
 return 1;
}

int wifi_net_tcp4_build(uint8_t*out,size_t cap,uint16_t id,uint32_t src,uint32_t dst,
                        uint16_t sport,uint16_t dport,uint32_t seq,uint32_t ack,
                        uint8_t flags,uint16_t window,const void*payload,size_t len){
 if(!out||(!payload&&len)||len>1500-40||cap<40+len)return 0;
 const size_t total=20+20+len;
 for(unsigned i=0;i<20;i++)out[i]=0;
 out[0]=0x45;out[2]=(uint8_t)(total>>8);out[3]=(uint8_t)total;
 w16be(out+4,id);w16be(out+6,0x4000); /* don't fragment */
 out[8]=64;out[9]=6;
 w32be(out+12,src);w32be(out+16,dst);
 w16be(out+10,wifi_net_checksum(out,20));
 uint8_t*t=out+20;
 for(unsigned i=0;i<20;i++)t[i]=0;
 w16be(t,sport);w16be(t+2,dport);
 w32be(t+4,seq);w32be(t+8,ack);
 t[12]=5u<<4;t[13]=flags;
 w16be(t+14,window);
 if(len)copy(t+20,payload,len);
 const uint16_t check=transport_checksum(src,dst,6,t,20+len);
 w16be(t+16,check);
 return (int)total;
}
int wifi_net_tcp4_parse(const void*data,size_t len,uint32_t*src,uint32_t*dst,
                        uint16_t*sport,uint16_t*dport,uint32_t*seq,uint32_t*ack,
                        uint8_t*flags,uint16_t*window,const uint8_t**payload,size_t*plen){
 if(!data||!src||!dst||!sport||!dport||!seq||!ack||!flags||!window||!payload||!plen||
    len<IPV4_MIN+TCP_MIN)return 0;
 const uint8_t*p=data;
 if((p[0]>>4)!=4)return 0;
 const size_t ihl=(size_t)(p[0]&15u)*4;
 if(ihl<20||ihl>len)return 0;
 const size_t total=be16(p+2);
 if(total<ihl+TCP_MIN||total>len)return 0;
 if(wifi_net_checksum(p,ihl)!=0)return 0;
 if(be16(p+6)&0x3fffu)return 0; /* no fragments */
 if(p[9]!=6)return 0;
 const uint8_t*t=p+ihl;
 const size_t tlen=total-ihl;
 const size_t off=(size_t)(t[12]>>4)*4;
 if(off<TCP_MIN||off>tlen)return 0;
 if(be16(t+16)==0)return 0; /* TCP checksum is mandatory */
 if(transport_checksum(be32(p+12),be32(p+16),6,t,tlen)!=0)return 0;
 *src=be32(p+12);*dst=be32(p+16);
 *sport=(uint16_t)be16(t);*dport=(uint16_t)be16(t+2);
 *seq=be32(t+4);*ack=be32(t+8);
 *flags=t[13];*window=(uint16_t)be16(t+14);
 *payload=t+off;*plen=tlen-off;
 return 1;
}

static uint16_t icmp_checksum(const uint8_t*p,size_t n){return wifi_net_checksum(p,n);}
void wifi_icmp_start(struct wifi_icmp*r,uint32_t src,uint32_t dst,uint16_t id,uint16_t seq,
                     const void*payload,size_t n){
 if(!r)return;
 for(size_t i=0;i<sizeof *r;i++)((uint8_t*)r)[i]=0;
 r->src=src;r->dst=dst;r->id=id;r->seq=seq;
 if(n>sizeof r->payload||(n&&!payload)){r->phase=WIFI_ICMP_FAILED;r->error=WIFI_ICMP_BAD_PARAM;return;}
 r->payload_len=(uint8_t)n;
 if(n)copy(r->payload,payload,n);
 r->phase=WIFI_ICMP_SEND;
}
int wifi_icmp_build(struct wifi_icmp*r,uint8_t*out,size_t cap){
 if(!r||!out||r->phase!=WIFI_ICMP_SEND)return 0;
 const size_t ilen=8+(size_t)r->payload_len,total=20+ilen;
 if(cap<total)return 0;
 for(unsigned i=0;i<20;i++)out[i]=0;
 out[0]=0x45;out[2]=(uint8_t)(total>>8);out[3]=(uint8_t)total;
 w16be(out+4,0x4040);w16be(out+6,0x4000);
 out[8]=64;out[9]=1;w32be(out+12,r->src);w32be(out+16,r->dst);
 w16be(out+10,wifi_net_checksum(out,20));
 uint8_t*ic=out+20;
 ic[0]=8;ic[1]=0;w16be(ic+2,0);
 w16be(ic+4,r->id);w16be(ic+6,r->seq);
 if(r->payload_len)copy(ic+8,r->payload,r->payload_len);
 w16be(ic+2,icmp_checksum(ic,ilen));
 r->phase=WIFI_ICMP_WAIT;
 return (int)total;
}
enum wifi_icmp_error wifi_icmp_rx(struct wifi_icmp*r,const void*data,size_t len){
 if(!r||!data||len<28)return WIFI_ICMP_BAD_PARAM;
 if(r->phase!=WIFI_ICMP_WAIT)return WIFI_ICMP_STATE;
 const uint8_t*p=data;
 if((p[0]>>4)!=4)goto bad;
 const size_t ihl=(size_t)(p[0]&15u)*4;
 if(ihl<20||ihl>len)goto bad;
 const size_t total=be16(p+2);
 const size_t want=20+8+(size_t)r->payload_len;
 if(total<want||total>len||wifi_net_checksum(p,ihl)!=0)goto bad;
 if(be16(p+6)&0x3fffu)goto bad;
 if(p[9]!=1)goto bad;
 if(be32(p+12)!=r->dst||be32(p+16)!=r->src)goto bad;
 const uint8_t*ic=p+ihl;
 const size_t ilen=total-ihl;
 if(ilen<8||ic[0]!=0||ic[1]!=0||be16(ic+4)!=r->id||be16(ic+6)!=r->seq)goto bad;
 if(icmp_checksum(ic,ilen)!=0)goto bad;
 if(ilen!=8+(size_t)r->payload_len)goto bad;
 for(unsigned i=0;i<r->payload_len;i++)if(ic[8+i]!=r->payload[i])goto bad;
 r->phase=WIFI_ICMP_DONE;r->error=WIFI_ICMP_OK;
 return WIFI_ICMP_OK;
bad:
 r->phase=WIFI_ICMP_FAILED;r->error=WIFI_ICMP_BAD_FRAME;
 return WIFI_ICMP_BAD_FRAME;
}
int wifi_icmp_timeout(struct wifi_icmp*r){
 if(!r||r->phase!=WIFI_ICMP_WAIT)return 0;
 if(r->retries>=4){r->phase=WIFI_ICMP_FAILED;r->error=WIFI_ICMP_TIMEOUT;return 0;}
 r->retries++;r->phase=WIFI_ICMP_SEND;return 1;
}
