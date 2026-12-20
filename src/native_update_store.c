#include "native_update_store.h"
#include "update_snapshot.h"
#include "update_manifest.h"

static unsigned char update_payload[SIGNED_UPDATE_PAYLOAD_LIMIT];
static unsigned char update_workspace[SIGNED_UPDATE_WORKSPACE_SIZE];

struct store {
 const struct update_snapshot *snap;
 const unsigned char *manifest;
 size_t manifest_len;
 const unsigned char *sig;
 size_t sig_len;
 const unsigned char *payload;
 size_t payload_len;
 char incoming_sha[65];
 uint8_t staged_ready;
};

static size_t text_len(const char*s){size_t n=0;while(s&&s[n])n++;return n;}
static int text_equal(const char*a,const char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static int bytes_equal(const unsigned char*a,const unsigned char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static void copy_bytes(unsigned char*d,const unsigned char*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}
static int starts_with(const char*s,const char*prefix){
 const size_t n=text_len(prefix);
 for(size_t i=0;i<n;i++)if(s[i]!=prefix[i])return 0;
 return 1;
}
static int hex_digit(char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}
static int version_path(const char*path,char sha[65],const char**file){
 const char*prefix="VORAMNIA/VERSIONS/";
 if(!starts_with(path,prefix))return 0;
 const char*p=path+text_len(prefix);
 for(unsigned i=0;i<64;i++)if(!hex_digit(p[i]))return 0;
 if(p[64]!='/')return 0;
 for(unsigned i=0;i<64;i++)sha[i]=p[i];
 sha[64]=0;*file=p+65;return 1;
}
static void hex_encode(const unsigned char in[32],char out[65]){
 static const char digits[]="0123456789abcdef";
 for(unsigned i=0;i<32;i++){out[2*i]=digits[in[i]>>4];out[2*i+1]=digits[in[i]&15];}
 out[64]=0;
}
static int serve(const unsigned char*src,size_t len,unsigned char*buf,size_t cap,size_t*got){
 if(!src||!buf||!got)return -1;
 if(len>cap)return -2;
 copy_bytes(buf,src,len);*got=len;return 1;
}
static int read_file(void*ctx,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct store*s=ctx;
 if(!s||!path||!buf||!got)return -1;
 const struct update_snapshot*snap=s->snap;
 if(text_equal(path,"VORAMNIA/OWNER.DER",18)){
  if(!snap||!snap->valid||!snap->has_owner)return 0;
  return serve(snap->trusted_key_der,SIGNED_UPDATE_KEY_SIZE,buf,cap,got);
 }
 if(text_equal(path,"VORAMNIA/KEY.DER",16)){
  if(!snap||!snap->valid)return 0;
  return serve(snap->factory_key_der,SIGNED_UPDATE_KEY_SIZE,buf,cap,got);
 }
 if(text_equal(path,"VORAMNIA/FACTORY.TXT",20)){
  if(!snap||!snap->valid)return 0;
  return serve(snap->factory_marker,sizeof snap->factory_marker,buf,cap,got);
 }
 if(text_equal(path,"EFI/BOOT/BOOTX64.EFI",20)){
  if(!snap||!snap->valid)return 0;
  return serve(snap->active_payload,snap->active_len,buf,cap,got);
 }
 if(text_equal(path,"VORAMNIA/INCOMING/manifest.bin",30))
  return serve(s->manifest,s->manifest_len,buf,cap,got);
 if(text_equal(path,"VORAMNIA/INCOMING/manifest.sig",30))
  return serve(s->sig,s->sig_len,buf,cap,got);
 if(text_equal(path,"VORAMNIA/INCOMING/BOOTX64.EFI",29))
  return serve(s->payload,s->payload_len,buf,cap,got);
 char sha[65];const char*file=0;
 if(!version_path(path,sha,&file))return 0;
 if(snap&&snap->valid&&text_equal(sha,snap->active_sha,64)){
  if(text_equal(file,"BOOTX64.EFI",11))return serve(snap->active_payload,snap->active_len,buf,cap,got);
  if(text_equal(file,"manifest.bin",12))return serve(snap->active_manifest,sizeof snap->active_manifest,buf,cap,got);
  if(text_equal(file,"manifest.sig",12))return serve(snap->active_sig,sizeof snap->active_sig,buf,cap,got);
  if(text_equal(file,"PIN.DER",7)&&snap->has_pin)return serve(snap->pin_der,SIGNED_UPDATE_KEY_SIZE,buf,cap,got);
  return 0;
 }
 if(snap&&snap->valid&&text_equal(sha,snap->factory_sha,64)){
  if(text_equal(file,"BOOTX64.EFI",11))return serve(snap->factory_payload,snap->factory_len,buf,cap,got);
  if(text_equal(file,"manifest.bin",12))return serve(snap->factory_manifest,sizeof snap->factory_manifest,buf,cap,got);
  if(text_equal(file,"manifest.sig",12))return serve(snap->factory_sig,sizeof snap->factory_sig,buf,cap,got);
  return 0;
 }
 if(s->staged_ready&&text_equal(sha,s->incoming_sha,64)){
  if(text_equal(file,"BOOTX64.EFI",11))return serve(s->payload,s->payload_len,buf,cap,got);
  if(text_equal(file,"manifest.bin",12))return serve(s->manifest,s->manifest_len,buf,cap,got);
  if(text_equal(file,"manifest.sig",12))return serve(s->sig,s->sig_len,buf,cap,got);
 }
 return 0;
}
static int write_file(void*ctx,const char*path,const unsigned char*buf,size_t len){
 struct store*s=ctx;
 if(!s||!path||(!buf&&len))return 0;
 char sha[65];const char*file=0;
 if(!version_path(path,sha,&file)||!text_equal(sha,s->incoming_sha,64))return 0;
 if(text_equal(file,"BOOTX64.EFI",11)){
  if(len!=s->payload_len||!bytes_equal(buf,s->payload,len))return 0;
 }else if(text_equal(file,"manifest.bin",12)){
  if(len!=s->manifest_len||!bytes_equal(buf,s->manifest,len))return 0;
 }else if(text_equal(file,"manifest.sig",12)){
  if(len!=s->sig_len||!bytes_equal(buf,s->sig,len))return 0;
 }else return 0;
 s->staged_ready=1;return 1;
}
static int replace_file(void*ctx,const char*path,const unsigned char*buf,size_t len){
 (void)ctx;(void)path;(void)buf;(void)len;return 0;
}
static int free_bytes(void*ctx,uint64_t*out){
 (void)ctx;if(!out)return 0;*out=16u*1024u*1024u;return 1;
}

unsigned char *native_update_payload(void){return update_payload;}
size_t native_update_payload_cap(void){return sizeof update_payload;}

int native_update_stage_cb(void *ctx,const unsigned char *manifest,size_t manifest_len,
 const unsigned char *sig,size_t sig_len,const unsigned char *payload,size_t payload_len,
 struct signed_update_report *report){
 struct store s;
 s.snap=ctx;s.manifest=manifest;s.manifest_len=manifest_len;
 s.sig=sig;s.sig_len=sig_len;s.payload=payload;s.payload_len=payload_len;
 s.staged_ready=0;
 unsigned char digest[32];update_sha256(payload,payload_len,digest);hex_encode(digest,s.incoming_sha);
 struct signed_update_io io={&s,read_file,write_file,replace_file,free_bytes,0,0,0,0,0};
 return (int)signed_update_stage(&io,update_workspace,sizeof update_workspace,report);
}
