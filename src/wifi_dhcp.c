#include "wifi_dhcp.h"

enum { DHCP_FIXED=240, DHCP_MIN=244, OPT_MSG=53, OPT_SERVER=54, OPT_LEASE=51,
       OPT_MASK=1, OPT_ROUTER=3, OPT_DNS=6, OPT_REQ_IP=50 };
static uint32_t be32(const uint8_t*p){
 return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static void w32be(uint8_t*p,uint32_t v){
 p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}
static void copy(uint8_t*d,const uint8_t*s,size_t n){
 for(size_t i=0;i<n;i++)d[i]=s[i];
}
static int mask_ok(uint32_t m){
 if(!m)return 0;
 const uint32_t inv=~m;
 return (inv&(inv+1))==0;
}
static void fail(struct wifi_dhcp*d,enum wifi_dhcp_error e){
 d->phase=WIFI_DHCP_FAILED;d->error=(uint8_t)e;
}
void wifi_dhcp_start(struct wifi_dhcp*d,const uint8_t mac[6],uint32_t xid){
 if(!d)return;
 for(size_t i=0;i<sizeof *d;i++)((uint8_t*)d)[i]=0;
 if(!mac||!xid){d->phase=WIFI_DHCP_FAILED;d->error=WIFI_DHCP_BAD_PARAM;return;}
 copy(d->mac,mac,6);d->xid=xid;d->phase=WIFI_DHCP_DISCOVER_SEND;
}
static int build(struct wifi_dhcp*d,uint8_t*out,size_t cap,int request){
 if(!d||!out||cap<300)return 0;
 for(unsigned i=0;i<300;i++)out[i]=0;
 out[0]=1;out[1]=1;out[2]=6;out[3]=0;
 w32be(out+4,d->xid);
 /* Flags: broadcast replies allowed until the lease is bound. */
 out[10]=0x80;
 copy(out+28,d->mac,6);
 out[236]=99;out[237]=130;out[238]=83;out[239]=99;
 size_t at=DHCP_FIXED;
 out[at++]=OPT_MSG;out[at++]=1;out[at++]=(uint8_t)(request?3:1);
 out[at++]=61;out[at++]=7;out[at++]=1;copy(out+at,d->mac,6);at+=6;
 if(request){
  out[at++]=OPT_REQ_IP;out[at++]=4;w32be(out+at,d->offered);at+=4;
  out[at++]=OPT_SERVER;out[at++]=4;w32be(out+at,d->server);at+=4;
 }
 out[at++]=55;out[at++]=3;out[at++]=OPT_MASK;out[at++]=OPT_ROUTER;out[at++]=OPT_DNS;
 out[at++]=255;
 d->phase=request?WIFI_DHCP_ACK_WAIT:WIFI_DHCP_OFFER_WAIT;
 return (int)at;
}
int wifi_dhcp_next(struct wifi_dhcp*d,uint8_t*out,size_t cap){
 if(!d||!out)return 0;
 if(d->phase==WIFI_DHCP_DISCOVER_SEND)return build(d,out,cap,0);
 if(d->phase==WIFI_DHCP_REQUEST_SEND)return build(d,out,cap,1);
 return 0;
}
static void fail_outer(struct wifi_dhcp*d,enum wifi_dhcp_error e){
 fail(d,e);
}
enum wifi_dhcp_error wifi_dhcp_rx(struct wifi_dhcp*d,const void*data,size_t len){
 if(!d||!data)return WIFI_DHCP_BAD_PARAM;
 if(d->phase==WIFI_DHCP_FAILED)return (enum wifi_dhcp_error)d->error;
 if(d->phase!=WIFI_DHCP_OFFER_WAIT&&d->phase!=WIFI_DHCP_ACK_WAIT)return WIFI_DHCP_STATE;
 if(len<DHCP_MIN||len>600)goto bad;
 const uint8_t*p=data;
 if(p[0]!=2||p[1]!=1||p[2]!=6||p[3]!=0)goto bad;
 if(be32(p+4)!=d->xid)goto bad;
 if(p[236]!=99||p[237]!=130||p[238]!=83||p[239]!=99)goto bad;
 if(!((p[28]==d->mac[0]&&p[29]==d->mac[1]&&p[30]==d->mac[2]&&
       p[31]==d->mac[3]&&p[32]==d->mac[4]&&p[33]==d->mac[5])))goto bad;
 const uint32_t yiaddr=be32(p+16);
 if(!yiaddr||yiaddr==0xffffffffu)goto bad;
 unsigned type=0,seen_type=0,seen_server=0,seen_lease=0,seen_mask=0,seen_router=0,seen_dns=0,seen_end=0;
 uint32_t server=0,lease=0,mask=0,router=0,dns[2]={0,0};
 for(size_t at=DHCP_FIXED;at<len;){
  const uint8_t opt=p[at++];
  if(opt==0)continue;
  if(opt==255){seen_end=1;break;}
  if(at>=len)goto bad;
  const unsigned n=p[at++];
  if(n>len-at)goto bad;
  const uint8_t*v=p+at;at+=n;
  switch(opt){
  case OPT_MSG:
   if(n!=1||seen_type++)goto bad;
   type=v[0];break;
  case OPT_SERVER:
   if(n!=4||seen_server++)goto bad;
   server=be32(v);break;
  case OPT_LEASE:
   if(n!=4||seen_lease++)goto bad;
   lease=be32(v);break;
  case OPT_MASK:
   if(n!=4||seen_mask++)goto bad;
   mask=be32(v);break;
  case OPT_ROUTER:
   if(n!=4||seen_router++)goto bad;
   router=be32(v);break;
  case OPT_DNS:
   if(n!=4&&n!=8)goto bad;
   if(seen_dns++)goto bad;
   dns[0]=be32(v);if(n==8)dns[1]=be32(v+4);break;
  default:break;
  }
 }
 if(!seen_end||!seen_type||!seen_server||!lease||!mask_ok(mask)||!router||!dns[0])goto bad;
 if(d->phase==WIFI_DHCP_OFFER_WAIT){
  if(type==6){fail_outer(d,WIFI_DHCP_NAK);return WIFI_DHCP_NAK;}
  if(type!=2)goto bad;
  d->offered=yiaddr;d->server=server;
  d->phase=WIFI_DHCP_REQUEST_SEND;d->retries=0;
  return WIFI_DHCP_OK;
 }
 if(type==6){fail_outer(d,WIFI_DHCP_NAK);return WIFI_DHCP_NAK;}
 if(type!=5||yiaddr!=d->offered||server!=d->server)goto bad;
 d->lease.address=yiaddr;d->lease.mask=mask;d->lease.gateway=router;
 d->lease.dns[0]=dns[0];d->lease.dns[1]=dns[1];d->lease.server=server;
 d->lease.lease_seconds=lease;
 d->phase=WIFI_DHCP_BOUND;
 return WIFI_DHCP_OK;
bad:
 fail_outer(d,WIFI_DHCP_BAD_FRAME);
 return WIFI_DHCP_BAD_FRAME;
}
int wifi_dhcp_timeout(struct wifi_dhcp*d){
 if(!d||d->phase==WIFI_DHCP_FAILED||d->phase==WIFI_DHCP_BOUND)return 0;
 if(d->retries>=4){fail(d,WIFI_DHCP_TIMEOUT);return 0;}
 d->retries++;
 if(d->phase==WIFI_DHCP_OFFER_WAIT){d->phase=WIFI_DHCP_DISCOVER_SEND;return 1;}
 if(d->phase==WIFI_DHCP_ACK_WAIT){d->phase=WIFI_DHCP_REQUEST_SEND;return 1;}
 return 1;
}
