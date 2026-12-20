#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include "wifi_update.h"
#include "wifi_net.h"
#include "persist_update.h"

struct host_io { const char *root; const char *tear_path; size_t tear_bytes; int free_override; uint64_t free_value; };

static int safe_path(const struct host_io*h,const char*path,char*out,size_t cap){
 if(!path||!*path||path[0]=='/')return 0;
 size_t rn=strlen(h->root),pn=strlen(path);
 if(rn+1+pn+1>cap)return 0;
 for(size_t i=0;i<pn;i++){
  if(path[i]=='\\')return 0;
  if(path[i]=='.'&&(i==0||path[i-1]=='/')&&(path[i+1]==0||path[i+1]=='/'))return 0;
  if(path[i]=='.'&&i>=2&&path[i-1]=='.'&&path[i-2]=='/'&&(path[i+1]==0||path[i+1]=='/'))return 0;
 }
 memcpy(out,h->root,rn);out[rn]='/';memcpy(out+rn+1,path,pn+1);
 return 1;
}

static int mkdir_parents(const char*path){
 char copy[1024];size_t n=strlen(path);
 if(n>=sizeof copy)return 0;
 memcpy(copy,path,n+1);
 for(char*p=copy+1;*p;p++)if(*p=='/'){
  *p=0;
  if(mkdir(copy,0755)&&errno!=EEXIST)return 0;
  *p='/';
 }
 return 1;
}

static int read_file(void*context,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct host_io*h=context;char full[1024];
 if(!h||!buf||!got||!safe_path(h,path,full,sizeof full))return -1;
 FILE*f=fopen(full,"rb");
 if(!f)return errno==ENOENT?0:-1;
 struct stat st;
 if(fstat(fileno(f),&st)||!S_ISREG(st.st_mode)){fclose(f);return -1;}
 if((uint64_t)st.st_size>cap){fclose(f);return -2;}
 size_t size=(size_t)st.st_size;
 if(size&&fread(buf,1,size,f)!=size){fclose(f);return -1;}
 if(fclose(f))return -1;
 *got=size;return 1;
}

static int tear_match(const struct host_io*h,const char*path){
 if(!h->tear_path)return 0;
 if(!strcmp(h->tear_path,path))return 1;
 size_t n=strlen(h->tear_path);
 return n+4==strlen(path)&&!strncmp(h->tear_path,path,n)&&!strcmp(path+n,".TMP");
}

static int write_file(void*context,const char*path,const unsigned char*buf,size_t len){
 struct host_io*h=context;char full[1024];
 if(!h||(!buf&&len)||!safe_path(h,path,full,sizeof full)||!mkdir_parents(full))return 0;
 FILE*f=fopen(full,"wb");
 if(!f)return 0;
 size_t write_count=len;
 const int tear=tear_match(h,path);
 if(tear)write_count=h->tear_bytes<len?h->tear_bytes:len;
 if(write_count&&fwrite(buf,1,write_count,f)!=write_count){fclose(f);return 0;}
 int ok=!fflush(f)&&!fsync(fileno(f));
 if(fclose(f))ok=0;
 if(tear)return 0;
 return ok;
}

static int rename_file(void*context,const char*from,const char*to){
 struct host_io*h=context;char a[1024],b[1024];
 if(!h||!safe_path(h,from,a,sizeof a)||!safe_path(h,to,b,sizeof b))return 0;
 return rename(a,b)==0;
}

static int delete_file(void*context,const char*path){
 struct host_io*h=context;char full[1024];
 if(!h||!safe_path(h,path,full,sizeof full))return 0;
 return unlink(full)==0||errno==ENOENT;
}

static int free_bytes(void*context,uint64_t*out){
 struct host_io*h=context;if(!h||!out)return 0;
 if(h->free_override){*out=h->free_value;return 1;}
 struct statvfs s;
 if(statvfs(h->root,&s))return 0;
 *out=(uint64_t)s.f_bavail*(uint64_t)s.f_frsize;return 1;
}

static unsigned char *workspace;

static int stage_cb(void*ctx,const unsigned char*manifest,size_t manifest_len,
                    const unsigned char*sig,size_t sig_len,
                    const unsigned char*payload,size_t payload_len,
                    struct signed_update_report*report){
 struct host_io*h=ctx;
 if(!h||!manifest||!sig||!payload||!report)return SU_IO_ERROR;
 if(manifest_len!=WIFI_UPDATE_MANIFEST_SIZE||sig_len!=WIFI_UPDATE_SIGNATURE_SIZE)
  return SU_INVALID_MANIFEST;
 if(payload_len>SIGNED_UPDATE_PAYLOAD_LIMIT)return SU_BAD_SIZE;
 if(!write_file(h,"VORAMNIA/INCOMING/manifest.bin",manifest,manifest_len))return SU_IO_ERROR;
 if(!write_file(h,"VORAMNIA/INCOMING/manifest.sig",sig,sig_len))return SU_IO_ERROR;
 struct signed_update_io io={h,read_file,write_file,write_file,free_bytes,rename_file,delete_file,0,0,0};
 enum persist_update_status ps=persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,
  payload,payload_len,workspace,PERSIST_UPDATE_WORKSPACE_SIZE);
 if(ps!=PU_OK)return ps==PU_NO_SPACE?SU_NO_SPACE:SU_IO_ERROR;
 ps=persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"VORAMNIA/INCOMING/BOOTX64.EFI",
  workspace,PERSIST_UPDATE_WORKSPACE_SIZE,0);
 if(ps!=PU_APPLIED)return ps==PU_NO_SPACE?SU_NO_SPACE:SU_IO_ERROR;
 return (int)signed_update_stage(&io,workspace,PERSIST_UPDATE_WORKSPACE_SIZE,report);
}

static const char*su_name(enum signed_update_status s){
 switch(s){
 case SU_OK:return "SU_OK";
 case SU_IO_ERROR:return "SU_IO_ERROR";
 case SU_BAD_KEY:return "SU_BAD_KEY";
 case SU_ABSENT:return "SU_ABSENT";
 case SU_UNSIGNED:return "SU_UNSIGNED";
 case SU_BAD_SIGNATURE:return "SU_BAD_SIGNATURE";
 case SU_INVALID_MANIFEST:return "SU_INVALID_MANIFEST";
 case SU_BAD_SIZE:return "SU_BAD_SIZE";
 case SU_BAD_HASH:return "SU_BAD_HASH";
 case SU_NOT_PE:return "SU_NOT_PE";
 case SU_NOT_NEWER:return "SU_NOT_NEWER";
 case SU_NO_SPACE:return "SU_NO_SPACE";
 case SU_BAD_RECOVERY:return "SU_BAD_RECOVERY";
 case SU_UNKNOWN_ACTIVE:return "SU_UNKNOWN_ACTIVE";
 case SU_NOT_STAGED:return "SU_NOT_STAGED";
 case SU_DENIED:return "SU_DENIED";
 case SU_STAGED:return "SU_STAGED";
 case SU_APPLIED:return "SU_APPLIED";
 case SU_ROLLED_BACK:return "SU_ROLLED_BACK";
 default:return "SU_UNKNOWN";
 }
}

static const char*wu_name(uint8_t s){
 switch(s){
 case WU_IDLE:return "WU_IDLE";
 case WU_FETCHING:return "WU_FETCHING";
 case WU_FETCHED:return "WU_FETCHED";
 case WU_STAGED:return "WU_STAGED";
 case WU_BAD_URL:return "WU_BAD_URL";
 case WU_HTTPS_UNSUPPORTED:return "WU_HTTPS_UNSUPPORTED";
 case WU_DNS_FAILED:return "WU_DNS_FAILED";
 case WU_TCP_FAILED:return "WU_TCP_FAILED";
 case WU_TIMEOUT:return "WU_TIMEOUT";
 case WU_HTTP_ERROR:return "WU_HTTP_ERROR";
 case WU_REDIRECT_REFUSED:return "WU_REDIRECT_REFUSED";
 case WU_TOO_LARGE:return "WU_TOO_LARGE";
 case WU_BAD_RESPONSE:return "WU_BAD_RESPONSE";
 case WU_STORE_ERROR:return "WU_STORE_ERROR";
 case WU_VERIFY_REFUSED:return "WU_VERIFY_REFUSED";
 case WU_NO_ACTION:return "WU_NO_ACTION";
 default:return "WU_UNKNOWN";
 }
}

static int send_all(int fd,const unsigned char*buf,size_t len){
 size_t off=0;
 while(off<len){
  ssize_t n=send(fd,buf+off,len-off,0);
  if(n>0){off+=(size_t)n;continue;}
  if(n<0&&errno==EINTR)continue;
  return 0;
 }
 return 1;
}

static int connect_server(const struct wifi_update_url*url){
 int fd=socket(AF_INET,SOCK_STREAM,0);
 if(fd<0)return -1;
 struct sockaddr_in sa;
 memset(&sa,0,sizeof sa);
 sa.sin_family=AF_INET;
 sa.sin_port=htons(url->port);
 sa.sin_addr.s_addr=htonl(url->ip);
 struct timeval tv={0,100000};
 setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
 setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
 if(connect(fd,(struct sockaddr*)&sa,sizeof sa)){
  close(fd);return -1;
 }
 return fd;
}

static int read_response(int fd,unsigned char*buf,size_t cap,size_t*got){
 size_t total=0;
 for(;;){
  if(total==cap)break;
  ssize_t n=recv(fd,buf+total,cap-total,0);
  if(n>0){total+=(size_t)n;continue;}
  if(n==0){*got=total;return 0;}
  if(errno==EINTR)continue;
  if(errno==EAGAIN||errno==EWOULDBLOCK){*got=total;return 1;}
  *got=total;return -1;
 }
 *got=total;return 0;
}

static int feed_tcp(struct wifi_update*u,const struct wifi_update_url*url,uint32_t local_ip,
                    uint16_t client_port,uint32_t server_seq,uint32_t client_ack,
                    uint8_t flags,const unsigned char*payload,size_t len){
 uint8_t pkt[1500];
 if(len>1400)return 0;
 const int n=wifi_net_tcp4_build(pkt,sizeof pkt,0,url->ip,local_ip,url->port,client_port,
                                 server_seq,client_ack,flags,65535,payload,len);
 if(n<=0)return 0;
 return wifi_update_rx(u,pkt,(size_t)n);
}

int main(int argc,char**argv){
 const char*url_text=0,*root=0;
 static char tear_path[512];size_t tear_bytes=0;int tear=0;
 int free_override=0;uint64_t free_value=0;
 for(int i=1;i<argc;i++){
  if(!strcmp(argv[i],"--url")&&i+1<argc)url_text=argv[++i];
  else if(!strcmp(argv[i],"--root")&&i+1<argc)root=argv[++i];
  else if(!strcmp(argv[i],"--tear")&&i+1<argc){
   const char*value=argv[++i];const char*colon=strchr(value,':');
   if(!colon){fprintf(stderr,"bad --tear\n");return 2;}
   const size_t n=(size_t)(colon-value);
   if(n>=sizeof tear_path){fprintf(stderr,"bad --tear path\n");return 2;}
   memcpy(tear_path,value,n);tear_path[n]=0;
   tear_bytes=(size_t)strtoull(colon+1,0,10);tear=1;
  }else if(!strcmp(argv[i],"--free-bytes")&&i+1<argc){
   free_override=1;free_value=strtoull(argv[++i],0,10);
  }
  else{fprintf(stderr,"unexpected argument: %s\n",argv[i]);return 2;}
 }
 if(!url_text||!root){
  fprintf(stderr,"usage: wifi_update_host --url URL --root DIR [--tear PATH:N] [--free-bytes N]\n");return 2;
 }
 struct host_io h={root,tear?tear_path:0,tear_bytes,free_override,free_value};
 workspace=malloc(PERSIST_UPDATE_WORKSPACE_SIZE);
 unsigned char*payload=malloc(SIGNED_UPDATE_PAYLOAD_LIMIT);
 if(!workspace||!payload){fprintf(stderr,"allocation failed\n");return 3;}
 struct wifi_update_url url;
 uint8_t url_status=WU_BAD_URL;
 if(!wifi_update_parse_url(url_text,&url,&url_status)){
  printf("STATUS=%s STAGE=NONE SU=SU_OK STAGE_CALLED=0 VERSION=0 ACTIVE=0 FACTORY=0 SHA=\n",
         wu_name(url_status));
  free(workspace);free(payload);return 0;
 }
 const uint32_t local_ip=url.ip;
 struct wifi_update_request req={url_text,local_ip,payload,SIGNED_UPDATE_PAYLOAD_LIMIT,
                                 stage_cb,&h};
 struct wifi_update u;
 wifi_update_begin(&u,&url,&req);
 int fd=-1;
 uint16_t client_port=0;
 uint32_t server_iss=0,server_seq=0,client_ack=0;
 unsigned connections=0;
 int steps=0;
 while(!wifi_update_done(&u)&&steps++<200000){
  if(wifi_update_has_tx(&u)){
   uint8_t pkt[1500];size_t plen=0;
   if(!wifi_update_next_tx(&u,pkt,sizeof pkt,&plen))break;
   uint32_t src=0,dst=0,seq=0,ack=0;uint16_t sport=0,dport=0,window=0;
   uint8_t flags=0;const uint8_t*body=0;size_t body_len=0;
   if(!wifi_net_tcp4_parse(pkt,plen,&src,&dst,&sport,&dport,&seq,&ack,&flags,&window,
                           &body,&body_len))break;
   if(flags&WIFI_TCP_SYN){
    if(fd>=0){close(fd);fd=-1;}
    fd=connect_server(&url);
    if(fd<0){
     feed_tcp(&u,&url,local_ip,sport,0,0,WIFI_TCP_RST,0,0);
     continue;
    }
    client_port=sport;
    server_iss=0x12340000u+connections*0x1000u;
    server_seq=server_iss+1;
    client_ack=seq+1;
    connections++;
    feed_tcp(&u,&url,local_ip,client_port,server_iss,client_ack,
             WIFI_TCP_SYN|WIFI_TCP_ACK,0,0);
   }else if(flags&WIFI_TCP_FIN){
    client_ack=seq+1;
    if(fd>=0){close(fd);fd=-1;}
   }else if(body_len){
    client_ack=seq+(uint32_t)body_len;
    if(fd<0){
     fd=connect_server(&url);
     if(fd<0){feed_tcp(&u,&url,local_ip,client_port,0,0,WIFI_TCP_RST,0,0);continue;}
    }
    if(!send_all(fd,body,body_len)){close(fd);fd=-1;continue;}
    unsigned char resp[65536];size_t got=0;
    const int rr=read_response(fd,resp,sizeof resp,&got);
    size_t off=0;
    while(off<got&&!wifi_update_done(&u)){
     size_t chunk=got-off;
     if(chunk>512)chunk=512;
     if(!feed_tcp(&u,&url,local_ip,client_port,server_seq,client_ack,
                  WIFI_TCP_PSH|WIFI_TCP_ACK,resp+off,chunk))break;
     server_seq+=(uint32_t)chunk;off+=chunk;
    }
    if(rr==1&&got==0){
     if(!wifi_update_timeout(&u)){/* status set */}
    }else if(!wifi_update_done(&u)){
     feed_tcp(&u,&url,local_ip,client_port,server_seq,client_ack,
              WIFI_TCP_FIN|WIFI_TCP_ACK,0,0);
     server_seq++;
    }
    if(rr==0&&fd>=0){close(fd);fd=-1;}
   }
  }else{
   if(!wifi_update_timeout(&u)){/* status set or no progress */}
  }
 }
 if(fd>=0)close(fd);
 printf("STATUS=%s STAGE=%s SU=%s STAGE_CALLED=%u VERSION=%u ACTIVE=%u FACTORY=%u SHA=%s\n",
        wu_name(u.status),wifi_update_stage_text(u.stage),su_name((enum signed_update_status)u.su_status),
        (unsigned)u.stage_called,u.report.version,u.report.active_version,u.report.factory_version,
        u.report.sha);
 printf("TEXT=%s\n",wifi_update_status_text(u.status));
 free(workspace);free(payload);
 return 0;
}
