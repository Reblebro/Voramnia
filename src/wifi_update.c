#include "wifi_update.h"
#include "wifi_dns.h"
#include "wifi_net.h"

enum { TCP_CLOSED=0, TCP_SYN_SENT, TCP_ESTABLISHED, TCP_FIN_WAIT, TCP_DONE, TCP_FAILED };
enum { HTTP_HEADER=0, HTTP_BODY, HTTP_DONE, HTTP_FAILED };
enum { TX_NONE=0, TX_SYN, TX_ACK, TX_GET, TX_FIN, TX_RETRANSMIT };

static void zero(void*d,size_t n){volatile uint8_t*p=d;for(size_t i=0;i<n;i++)p[i]=0;}
static void copy(void*d,const void*s,size_t n){uint8_t*a=d;const uint8_t*b=s;for(size_t i=0;i<n;i++)a[i]=b[i];}
static size_t length(const char*s){size_t n=0;while(s&&s[n])n++;return n;}
static int equal(const char*a,const char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static char lower(char c){return c>='A'&&c<='Z'?(char)(c-'A'+'a'):c;}
static int seq_lt(uint32_t a,uint32_t b){return (int32_t)(a-b)<0;}
static int seq_le(uint32_t a,uint32_t b){return (int32_t)(a-b)<=0;}

static int parse_ipv4(const char*s,size_t n,uint32_t*out){
 if(!s||!n||n>15||!out)return 0;
 uint32_t ip=0;unsigned part=0,count=0,octet=0;
 for(size_t i=0;i<=n;i++){
  if(i==n||s[i]=='.'){
   if(!count||octet>255)return 0;
   ip=(ip<<8)|octet;part++;octet=0;count=0;
   if(i==n)break;
   continue;
  }
  if(s[i]<'0'||s[i]>'9')return 0;
  if(count==3)return 0;
  octet=octet*10u+(unsigned)(s[i]-'0');count++;
 }
 if(part!=4)return 0;
 *out=ip;return 1;
}

static int append(char*out,size_t cap,size_t*pos,const char*s,size_t n){
 if(*pos+n>=cap)return 0;
 copy(out+*pos,s,n);*pos+=n;out[*pos]=0;return 1;
}
static int append_text(char*out,size_t cap,size_t*pos,const char*s){return append(out,cap,pos,s,length(s));}
static int append_uint(char*out,size_t cap,size_t*pos,uint32_t v){
 char digits[10];unsigned n=0;
 do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);
 while(n)if(!append(out,cap,pos,&digits[--n],1))return 0;
 return 1;
}

int wifi_update_parse_url(const char*url,struct wifi_update_url*out,uint8_t*status){
 if(status)*status=WU_BAD_URL;
 if(!url||!out)return 0;
 zero(out,sizeof *out);
 size_t n=length(url);
 if(!n||n>=WIFI_UPDATE_URL_MAX)return 0;
 if(n>=8&&equal(url,"https://",8)){if(status)*status=WU_HTTPS_UNSUPPORTED;return 0;}
 if(n<7||!equal(url,"http://",7))return 0;
 size_t at=7;
 if(at>=n||url[at]=='/'||url[at]=='@')return 0;
 size_t auth=at;
 while(auth<n&&url[auth]!='/'&&url[auth]!='?'&&url[auth]!='#')auth++;
 if(auth<n&&url[auth]!='/')return 0; /* base URL must not carry a query or fragment */
 for(size_t i=at;i<auth;i++)if(url[i]=='@')return 0;
 size_t colon=(size_t)-1;
 for(size_t i=at;i<auth;i++)if(url[i]==':'){if(colon!=(size_t)-1)return 0;colon=i;}
 size_t host_end=colon==(size_t)-1?auth:colon;
 const size_t host_len=host_end-at;
 if(!host_len||host_len>WIFI_UPDATE_HOST_MAX)return 0;
 for(size_t i=0;i<host_len;i++){
  const unsigned char c=(unsigned char)url[at+i];
  if(c<33||c>126)return 0;
 }
 copy(out->host,url+at,host_len);out->host[host_len]=0;
 out->port=80;
 if(colon!=(size_t)-1){
  if(colon+1>=auth)return 0;
  uint32_t port=0;
  for(size_t i=colon+1;i<auth;i++){
   if(url[i]<'0'||url[i]>'9')return 0;
   port=port*10u+(uint32_t)(url[i]-'0');
   if(port>65535u)return 0;
  }
  if(!port)return 0;
  out->port=(uint16_t)port;
 }
 if(parse_ipv4(out->host,host_len,&out->ip))out->has_ip=1;
 else if(!wifi_dns_hostname_valid(out->host,host_len))return 0;
 size_t path_len=0;
 if(auth<n){
  path_len=n-auth;
  if(path_len>=WIFI_UPDATE_PATH_MAX-1)return 0;
  for(size_t i=0;i<path_len;i++){
   const unsigned char c=(unsigned char)url[auth+i];
   if(c<33||c>126||c=='?'||c=='#')return 0;
  }
  copy(out->path,url+auth,path_len);out->path[path_len]=0;
 }else{
  out->path[0]='/';out->path[1]=0;path_len=1;
 }
 if(out->path[path_len-1]!='/'){
  if(path_len+1>=WIFI_UPDATE_PATH_MAX)return 0;
  out->path[path_len++]='/';out->path[path_len]=0;
 }
 if(status)*status=WU_IDLE;
 return 1;
}

static const char*file_name(uint8_t file){
 switch(file){
 case 0:return "manifest.bin";
 case 1:return "manifest.sig";
 default:return "BOOTX64.EFI";
 }
}

static int build_http_get(const struct wifi_update*u,char*out,size_t cap){
 size_t p=0;
 if(!append_text(out,cap,&p,"GET "))return 0;
 if(!append_text(out,cap,&p,u->url.path))return 0;
 if(!append_text(out,cap,&p,file_name(u->file)))return 0;
 if(!append_text(out,cap,&p," HTTP/1.1\r\nHost: "))return 0;
 if(!append_text(out,cap,&p,u->url.host))return 0;
 if(u->url.port!=80){
  if(!append_text(out,cap,&p,":"))return 0;
  if(!append_uint(out,cap,&p,u->url.port))return 0;
 }
 if(!append_text(out,cap,&p,"\r\nConnection: close\r\n\r\n"))return 0;
 return (int)p;
}

static void fail(struct wifi_update*u,uint8_t status){
 if(!u)return;
 u->status=status;u->error=status;
 u->http_state=HTTP_FAILED;u->tcp_state=TCP_FAILED;
 u->tx_kind=TX_NONE;
}

static void start_tcp(struct wifi_update*);
static void retry_file(struct wifi_update*u,uint8_t exhausted_status){
 if(u->restarts>=WIFI_UPDATE_RETRIES){fail(u,exhausted_status);return;}
 u->restarts++;
 start_tcp(u);
}
static void start_tcp(struct wifi_update*u){
 u->sport=(uint16_t)(49152u+(unsigned)u->file);
 u->dport=u->url.port;
 u->iss=0x564f0000u^((uint32_t)u->sport<<16)^u->dst^((uint32_t)u->file*0x01010101u);
 u->snd_nxt=u->iss;u->snd_una=u->iss;u->rcv_nxt=0;u->server_iss=0;
 u->tcp_state=TCP_SYN_SENT;u->http_state=HTTP_HEADER;
 u->header_len=0;u->body_len=0;u->content_length=0;u->have_length=0;
 u->retries=0;u->fin_sent=0;u->start_next_after_fin=0;u->send_get_after_ack=0;
 u->last_tx_len=0;u->last_flags=0;u->last_seq=0;
 switch(u->file){
 case 0:u->body=u->manifest;u->body_cap=sizeof u->manifest;break;
 case 1:u->body=u->sig;u->body_cap=sizeof u->sig;break;
 default:u->body=u->payload;u->body_cap=u->payload_cap;break;
 }
 u->tx_kind=TX_SYN;u->stage=WU_STAGE_TCP_SYN;
}

void wifi_update_begin(struct wifi_update*u,const struct wifi_update_url*url,
                       const struct wifi_update_request*req){
 if(!u)return;
 zero(u,sizeof *u);
 if(!url||!req){u->status=WU_BAD_URL;u->error=WU_BAD_URL;return;}
 u->url=*url;u->src=req->local_ip;u->dst=url->ip;u->has_ip=url->has_ip;
 u->payload=req->payload;u->payload_cap=req->payload_cap;
 u->stage_fn=req->stage;u->stage_ctx=req->stage_ctx;
 u->status=WU_FETCHING;u->stage=WU_STAGE_URL;u->file=0;
 if(!u->payload||!u->payload_cap||!u->stage_fn){fail(u,WU_STORE_ERROR);return;}
 if(u->has_ip)start_tcp(u);
 else u->stage=WU_STAGE_DNS;
}

void wifi_update_set_ip(struct wifi_update*u,uint32_t ip){
 if(!u||u->status!=WU_FETCHING||u->has_ip||!ip)return;
 u->dst=ip;u->has_ip=1;start_tcp(u);
}

int wifi_update_has_tx(const struct wifi_update*u){return u&&u->tx_kind!=TX_NONE;}

int wifi_update_next_tx(struct wifi_update*u,uint8_t*out,size_t cap,size_t*len){
 if(!u||!out||!len||u->tx_kind==TX_NONE)return 0;
 *len=0;
 if(u->tx_kind==TX_RETRANSMIT){
  if(!u->last_tx_len||u->last_tx_len>cap)return 0;
  copy(out,u->last_tx,u->last_tx_len);*len=u->last_tx_len;u->tx_kind=TX_NONE;return 1;
 }
 uint16_t id=(uint16_t)(0x5000u+((unsigned)u->file<<4)+u->retries);
 if(u->tx_kind==TX_SYN){
  const int n=wifi_net_tcp4_build(out,cap,id,u->src,u->dst,u->sport,u->dport,
   u->iss,0,WIFI_TCP_SYN,65535,0,0);
  if(n<=0)goto bad;
  copy(u->last_tx,out,(size_t)n);u->last_tx_len=(size_t)n;
  u->last_flags=WIFI_TCP_SYN;u->last_seq=u->iss;
  u->snd_nxt=u->iss+1;u->tcp_state=TCP_SYN_SENT;u->retries=0;
  u->tx_kind=TX_NONE;u->stage=WU_STAGE_TCP_SYN;*len=(size_t)n;return 1;
 }
 if(u->tx_kind==TX_ACK){
  const int n=wifi_net_tcp4_build(out,cap,id,u->src,u->dst,u->sport,u->dport,
   u->snd_nxt,u->rcv_nxt,WIFI_TCP_ACK,65535,0,0);
  if(n<=0)goto bad;
  u->tx_kind=TX_NONE;
  if(u->send_get_after_ack){u->send_get_after_ack=0;u->tx_kind=TX_GET;}
  *len=(size_t)n;return 1;
 }
 if(u->tx_kind==TX_GET){
  const int req=build_http_get(u,(char*)u->tx_buf,sizeof u->tx_buf);
  if(req<=0||(size_t)req>1460)goto bad;
  const int n=wifi_net_tcp4_build(out,cap,id,u->src,u->dst,u->sport,u->dport,
   u->snd_nxt,u->rcv_nxt,WIFI_TCP_PSH|WIFI_TCP_ACK,65535,u->tx_buf,(size_t)req);
  if(n<=0)goto bad;
  copy(u->last_tx,out,(size_t)n);u->last_tx_len=(size_t)n;
  u->last_flags=WIFI_TCP_PSH|WIFI_TCP_ACK;u->last_seq=u->snd_nxt;
  u->snd_nxt+=(uint32_t)req;u->tcp_state=TCP_ESTABLISHED;u->retries=0;
  u->tx_kind=TX_NONE;u->stage=WU_STAGE_HTTP_REQUEST;*len=(size_t)n;return 1;
 }
 if(u->tx_kind==TX_FIN){
  const int n=wifi_net_tcp4_build(out,cap,id,u->src,u->dst,u->sport,u->dport,
   u->snd_nxt,u->rcv_nxt,WIFI_TCP_FIN|WIFI_TCP_ACK,65535,0,0);
  if(n<=0)goto bad;
  copy(u->last_tx,out,(size_t)n);u->last_tx_len=(size_t)n;
  u->last_flags=WIFI_TCP_FIN|WIFI_TCP_ACK;u->last_seq=u->snd_nxt;
  u->snd_nxt+=1;u->tcp_state=TCP_FIN_WAIT;u->fin_sent=1;
  u->tx_kind=TX_NONE;
  if(u->start_next_after_fin){u->start_next_after_fin=0;u->file++;start_tcp(u);}
  *len=(size_t)n;return 1;
 }
bad:
 fail(u,WU_TCP_FAILED);return 0;
}

static int header_end(const uint8_t*p,size_t n){
 if(n<4)return -1;
 for(size_t i=0;i+3<n;i++)if(p[i]=='\r'&&p[i+1]=='\n'&&p[i+2]=='\r'&&p[i+3]=='\n')return (int)i;
 return -1;
}
static int header_name(const uint8_t*line,size_t n,const char*name){
 const size_t want=length(name);
 if(n<want+1)return 0;
 for(size_t i=0;i<want;i++)if(lower((char)line[i])!=lower(name[i]))return 0;
 return line[want]==':';
}
static int parse_decimal(const uint8_t*p,size_t n,size_t*out){
 if(!n||n>10)return 0;
 size_t v=0;
 for(size_t i=0;i<n;i++){
  if(p[i]<'0'||p[i]>'9')return 0;
  v=v*10u+(size_t)(p[i]-'0');
  if(v>(size_t)WIFI_UPDATE_PAYLOAD_LIMIT*4u)return 0;
 }
 *out=v;return 1;
}
static int parse_headers(struct wifi_update*u,size_t n){
 if(n<12)return 0;
 const uint8_t*h=u->header;
 if(!equal((const char*)h,"HTTP/1.",7)||h[7]<'0'||h[7]>'9'||h[8]!=' ')goto bad;
 if(h[9]<'0'||h[9]>'9'||h[10]<'0'||h[10]>'9'||h[11]<'0'||h[11]>'9')goto bad;
 const unsigned status=(unsigned)(h[9]-'0')*100u+(unsigned)(h[10]-'0')*10u+(unsigned)(h[11]-'0');
 if(status>=300&&status<400){fail(u,WU_REDIRECT_REFUSED);return 0;}
 if(status!=200){fail(u,WU_HTTP_ERROR);return 0;}
 size_t at=0;
 while(at<n){
  size_t end=at;
  while(end+1<n&&!(h[end]=='\r'&&h[end+1]=='\n'))end++;
  if(end+1>=n)goto bad;
  const size_t line_len=end-at;
  if(!line_len){at=end+2;break;}
  if(header_name(h+at,line_len,"Content-Length")){
   size_t p=at+15;
   while(p<end&&(h[p]==' '||h[p]=='\t'))p++;
   size_t value=0;
   if(!parse_decimal(h+p,end-p,&value))goto bad;
   if(u->have_length&&u->content_length!=value)goto bad;
   if(value>u->body_cap){fail(u,WU_TOO_LARGE);return 0;}
   u->content_length=value;u->have_length=1;
  }else if(header_name(h+at,line_len,"Transfer-Encoding")){
   fail(u,WU_BAD_RESPONSE);return 0;
  }else if(header_name(h+at,line_len,"Content-Encoding")){
   fail(u,WU_BAD_RESPONSE);return 0;
  }
  at=end+2;
 }
 if(!u->have_length){fail(u,WU_BAD_RESPONSE);return 0;}
 u->http_state=HTTP_BODY;
 if(u->content_length==0)u->http_state=HTTP_DONE;
 return 1;
bad:
 fail(u,WU_BAD_RESPONSE);return 0;
}
static int body_feed(struct wifi_update*u,const uint8_t*p,size_t n){
 if(!n)return 1;
 if(u->http_state==HTTP_DONE){fail(u,WU_BAD_RESPONSE);return 0;}
 if(u->body_len+n>u->content_length){fail(u,WU_BAD_RESPONSE);return 0;}
 if(u->body_len+n>u->body_cap){fail(u,WU_TOO_LARGE);return 0;}
 copy(u->body+u->body_len,p,n);u->body_len+=n;
 if(u->stage<WU_STAGE_HTTP_BODY)u->stage=WU_STAGE_HTTP_BODY;
 if(u->body_len==u->content_length)u->http_state=HTTP_DONE;
 return 1;
}
static int http_feed(struct wifi_update*u,const uint8_t*p,size_t n){
 if(u->http_state==HTTP_DONE){fail(u,WU_BAD_RESPONSE);return 0;}
 if(u->http_state==HTTP_BODY)return body_feed(u,p,n);
 if(u->http_state!=HTTP_HEADER)return 0;
 size_t take=n;
 if(u->header_len+take>sizeof u->header)take=sizeof u->header-u->header_len;
 copy(u->header+u->header_len,p,take);u->header_len+=take;
 const int end=header_end(u->header,u->header_len);
 if(end<0){
  if(u->header_len==sizeof u->header||take<n){fail(u,WU_BAD_RESPONSE);return 0;}
  if(u->stage<WU_STAGE_HTTP_HEADER)u->stage=WU_STAGE_HTTP_HEADER;
  return 1;
 }
 const size_t header_bytes=(size_t)end+4;
 if(!parse_headers(u,header_bytes))return 0;
 const size_t extra=u->header_len-header_bytes;
 if(extra&&!body_feed(u,u->header+header_bytes,extra))return 0;
 if(take<n&&!body_feed(u,p+take,n-take))return 0;
 u->header_len=0;
 return 1;
}

static void finish_file(struct wifi_update*u){
 if(u->file==0){
  if(u->body_len!=WIFI_UPDATE_MANIFEST_SIZE){fail(u,WU_BAD_RESPONSE);return;}
  u->manifest_len=u->body_len;u->stage=WU_STAGE_MANIFEST;u->restarts=0;
  u->tx_kind=TX_FIN;u->start_next_after_fin=1;return;
 }
 if(u->file==1){
  if(u->body_len!=WIFI_UPDATE_SIGNATURE_SIZE){fail(u,WU_BAD_RESPONSE);return;}
  u->sig_len=u->body_len;u->stage=WU_STAGE_SIGNATURE;u->restarts=0;
  u->tx_kind=TX_FIN;u->start_next_after_fin=1;return;
 }
 u->payload_len=u->body_len;u->stage=WU_STAGE_PAYLOAD;
 if(!u->stage_fn){fail(u,WU_STORE_ERROR);return;}
 u->stage_called=1;u->stage=WU_STAGE_STORE;
 const int r=u->stage_fn(u->stage_ctx,u->manifest,u->manifest_len,u->sig,u->sig_len,
                      u->payload,u->payload_len,&u->report);
 u->su_status=(uint8_t)r;
 if(r==SU_STAGED){u->status=WU_STAGED;u->stage=WU_STAGE_DONE;}
 else if(r==SU_IO_ERROR||r==SU_NO_SPACE){u->status=WU_STORE_ERROR;u->stage=WU_STAGE_STORE;}
 else{u->status=WU_VERIFY_REFUSED;u->stage=WU_STAGE_VERIFY;}
 u->error=u->status;
 u->tx_kind=TX_FIN;
}

int wifi_update_rx(struct wifi_update*u,const uint8_t*ip,size_t len){
 if(!u||!ip||u->status!=WU_FETCHING)return 0;
 uint32_t src=0,dst=0,seq=0,ack=0;uint16_t sport=0,dport=0,window=0;
 uint8_t flags=0;const uint8_t*payload=0;size_t plen=0;
 if(!wifi_net_tcp4_parse(ip,len,&src,&dst,&sport,&dport,&seq,&ack,&flags,&window,&payload,&plen))return 0;
 if(src!=u->dst||dst!=u->src||sport!=u->dport||dport!=u->sport)return 0;
 if(flags&WIFI_TCP_RST){retry_file(u,WU_TCP_FAILED);return 1;}
 if(seq_lt(u->snd_una,ack)&&seq_le(ack,u->snd_nxt)){
  u->snd_una=ack;u->retries=0;
  if(ack==u->snd_nxt&&u->last_flags==(WIFI_TCP_PSH|WIFI_TCP_ACK))u->last_tx_len=0;
 }
 if(u->tcp_state==TCP_SYN_SENT){
  if((flags&(WIFI_TCP_SYN|WIFI_TCP_ACK))==(WIFI_TCP_SYN|WIFI_TCP_ACK)&&ack==u->iss+1){
   u->server_iss=seq;u->rcv_nxt=seq+1;u->snd_una=ack;
   u->tcp_state=TCP_ESTABLISHED;u->retries=0;u->stage=WU_STAGE_TCP_ESTABLISHED;
   u->tx_kind=TX_ACK;u->send_get_after_ack=1;
  }
  return 1;
 }
 if(u->tcp_state!=TCP_ESTABLISHED&&u->tcp_state!=TCP_FIN_WAIT)return 1;
 if(plen){
  if(seq==u->rcv_nxt){
   u->rcv_nxt+=(uint32_t)plen;
   if(!http_feed(u,payload,plen))return 1;
   if(u->http_state==HTTP_DONE)finish_file(u);
   else u->tx_kind=TX_ACK;
  }else u->tx_kind=TX_ACK; /* duplicate or out of order: repeat our ACK */
  return 1;
 }
 if(flags&WIFI_TCP_FIN){
  if(seq+plen==u->rcv_nxt){
   u->rcv_nxt+=1;
   if(u->http_state==HTTP_DONE){if(u->tx_kind==TX_NONE)u->tx_kind=TX_FIN;}
   else retry_file(u,WU_BAD_RESPONSE);
  }
 }
 return 1;
}

int wifi_update_timeout(struct wifi_update*u){
 if(!u||u->status!=WU_FETCHING)return 0;
 if(u->retries>=WIFI_UPDATE_RETRIES){fail(u,WU_TIMEOUT);return 0;}
 u->retries++;
 if(u->tcp_state==TCP_SYN_SENT){u->tx_kind=u->last_tx_len?TX_RETRANSMIT:TX_SYN;return 1;}
 if(u->tcp_state==TCP_ESTABLISHED){
  if(u->last_tx_len&&u->last_flags==(WIFI_TCP_PSH|WIFI_TCP_ACK)&&u->snd_una!=u->snd_nxt)
   u->tx_kind=TX_RETRANSMIT;
  else u->tx_kind=TX_ACK;
  return 1;
 }
 if(u->tcp_state==TCP_FIN_WAIT){u->tx_kind=u->last_tx_len?TX_RETRANSMIT:TX_ACK;return 1;}
 return 0;
}

int wifi_update_done(const struct wifi_update*u){
 return u&&u->status!=WU_IDLE&&u->status!=WU_FETCHING&&u->tx_kind==TX_NONE;
}
int wifi_update_failed(const struct wifi_update*u){
 return u&&u->status!=WU_IDLE&&u->status!=WU_FETCHING&&u->status!=WU_STAGED;
}

const char*wifi_update_status_text(uint8_t status){
 switch(status){
 case WU_IDLE:return "NO UPDATE ACTION";
 case WU_FETCHING:return "FETCHING SIGNED UPDATE";
 case WU_FETCHED:return "UPDATE PACKAGE FETCHED";
 case WU_STAGED:return "SIGNED PACKAGE STAGED IN RAM";
 case WU_BAD_URL:return "UPDATE URL INVALID - REFUSED";
 case WU_HTTPS_UNSUPPORTED:return "HTTPS NOT AVAILABLE - REFUSED";
 case WU_DNS_FAILED:return "UPDATE HOST DNS FAILED";
 case WU_TCP_FAILED:return "UPDATE TCP FAILED";
 case WU_TIMEOUT:return "UPDATE FETCH TIMED OUT";
 case WU_HTTP_ERROR:return "UPDATE HTTP STATUS REFUSED";
 case WU_REDIRECT_REFUSED:return "UPDATE REDIRECT REFUSED";
 case WU_TOO_LARGE:return "UPDATE PACKAGE TOO LARGE - REFUSED";
 case WU_BAD_RESPONSE:return "UPDATE HTTP RESPONSE INVALID";
 case WU_STORE_ERROR:return "UPDATE STORE FAILED";
 case WU_VERIFY_REFUSED:return "SIGNED UPDATE REFUSED";
 case WU_NO_ACTION:return "NO UPDATE ACTION";
 default:return "UNKNOWN UPDATE STATUS";
 }
}
const char*wifi_update_stage_text(uint8_t stage){
 switch(stage){
 case WU_STAGE_NONE:return "NONE";
 case WU_STAGE_URL:return "URL";
 case WU_STAGE_DNS:return "DNS";
 case WU_STAGE_TCP_SYN:return "TCP SYN";
 case WU_STAGE_TCP_ESTABLISHED:return "TCP OPEN";
 case WU_STAGE_HTTP_REQUEST:return "HTTP REQUEST";
 case WU_STAGE_HTTP_HEADER:return "HTTP HEADER";
 case WU_STAGE_HTTP_BODY:return "HTTP BODY";
 case WU_STAGE_MANIFEST:return "MANIFEST";
 case WU_STAGE_SIGNATURE:return "SIGNATURE";
 case WU_STAGE_PAYLOAD:return "PAYLOAD";
 case WU_STAGE_STORE:return "STORE";
 case WU_STAGE_VERIFY:return "VERIFY";
 case WU_STAGE_DONE:return "DONE";
 default:return "UNKNOWN";
 }
}
