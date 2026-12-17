#include "wifi_dns.h"

static unsigned be16(const uint8_t*p){return ((unsigned)p[0]<<8)|p[1];}
static void w16be(uint8_t*p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static uint32_t be32(const uint8_t*p){
 return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static char lower(char c){return c>='A'&&c<='Z'?(char)(c-'A'+'a'):c;}
static void copy(char*d,const char*s,size_t n){
 for(size_t i=0;i<n;i++)d[i]=s[i];
}
int wifi_dns_hostname_valid(const char*s,size_t n){
 if(!s||n<1||n>253||s[n-1]=='.')return 0;
 size_t label=0;
 for(size_t i=0;i<n;i++){
  const unsigned char c=(unsigned char)s[i];
  if(c=='.'){
   if(!label||label>63||s[i-1]=='-')return 0;
   label=0;continue;
  }
  if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'))return 0;
  if(!label&&c=='-')return 0;
  if(++label>63)return 0;
 }
 return label>=1&&label<=63&&s[n-1]!='-';
}
void wifi_dns_start(struct wifi_dns*d,const char*host,uint16_t txid){
 if(!d)return;
 for(size_t i=0;i<sizeof *d;i++)((uint8_t*)d)[i]=0;
 if(!host||!txid)goto bad;
 size_t n=0;
 while(host[n]&&n<sizeof d->hostname)n++;
 if(!wifi_dns_hostname_valid(host,n))goto bad;
 d->host_len=(uint8_t)n;copy(d->hostname,host,n);d->txid=txid;
 d->phase=WIFI_DNS_SEND;
 return;
bad:
 d->phase=WIFI_DNS_FAILED;d->error=WIFI_DNS_BAD_PARAM;
}
int wifi_dns_next(struct wifi_dns*d,uint8_t*out,size_t cap){
 if(!d||!out||d->phase!=WIFI_DNS_SEND)return 0;
 const size_t need=12+2+(size_t)d->host_len+5;
 if(!d->host_len||cap<need)return 0;
 for(size_t i=0;i<need;i++)out[i]=0;
 w16be(out,(unsigned)d->txid);w16be(out+2,0x0100);w16be(out+4,1);
 size_t at=12,pos=0;
 while(pos<d->host_len){
  size_t start=pos;
  while(pos<d->host_len&&d->hostname[pos]!='.')pos++;
  const size_t n=pos-start;
  if(!n||n>63)return 0;
  out[at++]=(uint8_t)n;
  for(size_t i=0;i<n;i++)out[at++]=(uint8_t)d->hostname[start+i];
  if(pos<d->host_len)pos++;
 }
 out[at++]=0;
 w16be(out+at,1);w16be(out+at+2,1);at+=4;
 d->phase=WIFI_DNS_WAIT;
 return (int)at;
}
static int parse_name(const uint8_t*pkt,size_t len,size_t*offset,char*out,size_t cap){
 size_t at=*offset,next=0,outlen=0;
 int jumped=0;
 unsigned hops=0;
 if(at>=len)return 0;
 for(;;){
  if(at>=len)return 0;
  const uint8_t c=pkt[at];
  if(c==0){
   if(!jumped)next=at+1;
   break;
  }
  if((c&0xc0)==0xc0){
   if(at+1>=len)return 0;
   if(!jumped){next=at+2;jumped=1;}
   const size_t ptr=((size_t)(c&0x3f)<<8)|pkt[at+1];
   if(ptr>=len||++hops>16)return 0;
   at=ptr;continue;
  }
  if(c&0xc0)return 0;
  const size_t n=c;
  if(n>63||at+1+n>len)return 0;
  if(out){
   if(outlen&&outlen+1<cap)out[outlen++]='.';
   else if(outlen&&outlen+1>=cap)return 0;
   if(outlen+n+1>cap)return 0;
   for(size_t i=0;i<n;i++)out[outlen++]=lower((char)pkt[at+1+i]);
  }
  at+=1+n;
 }
 if(out){
  if(outlen>=cap)return 0;
  out[outlen]=0;
 }
 *offset=next;
 return 1;
}
static int host_eq(const struct wifi_dns*d,const char*decoded){
 if(!d->host_len)return 0;
 size_t n=0;
 while(decoded[n])n++;
 if(n!=d->host_len)return 0;
 for(size_t i=0;i<n;i++)if(lower(d->hostname[i])!=decoded[i])return 0;
 return 1;
}
enum wifi_dns_error wifi_dns_rx(struct wifi_dns*d,const void*data,size_t len){
 if(!d||!data||len<12)return WIFI_DNS_BAD_PARAM;
 if(d->phase==WIFI_DNS_FAILED)return (enum wifi_dns_error)d->error;
 if(d->phase!=WIFI_DNS_WAIT)return WIFI_DNS_STATE;
 const uint8_t*p=data;
 const unsigned flags=be16(p+2);
 if(be16(p)!=d->txid||!(flags&0x8000)||(flags&0x7800)||(flags&0x0200)||(flags&15u))goto bad;
 if(be16(p+4)!=1||be16(p+6)<1||be16(p+6)>16)goto bad;
 size_t at=12;
 char name[256];
 if(!parse_name(p,len,&at,name,sizeof name)||!host_eq(d,name))goto bad;
 if(at+4>len||be16(p+at)!=1||be16(p+at+2)!=1)goto bad;
 at+=4;
 const unsigned answers=be16(p+6);
 for(unsigned i=0;i<answers;i++){
  if(!parse_name(p,len,&at,0,0))goto bad;
  if(at+10>len)goto bad;
  const unsigned type=be16(p+at),cls=be16(p+at+2);
  const size_t rdlen=be16(p+at+8);
  at+=10;
  if(rdlen>len-at)goto bad;
  if(type==1&&cls==1){
   if(rdlen!=4)goto bad;
   const uint32_t addr=be32(p+at);
   if(!addr||addr==0xffffffffu)goto bad;
   d->address=addr;d->phase=WIFI_DNS_DONE;d->error=WIFI_DNS_OK;
   return WIFI_DNS_OK;
  }
  at+=rdlen;
 }
bad:
 d->phase=WIFI_DNS_FAILED;d->error=WIFI_DNS_BAD_FRAME;
 return WIFI_DNS_BAD_FRAME;
}
int wifi_dns_timeout(struct wifi_dns*d){
 if(!d||d->phase!=WIFI_DNS_WAIT)return 0;
 if(d->retries>=4){d->phase=WIFI_DNS_FAILED;d->error=WIFI_DNS_TIMEOUT;return 0;}
 d->retries++;d->phase=WIFI_DNS_SEND;return 1;
}
