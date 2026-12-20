#include "uefi_signed_update.h"
#include "signed_update.h"
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "update_snapshot.h"
#include "update_manifest.h"
#include "wifi_update.h"
#ifndef VORAMNIA_UPDATE_URL
#define VORAMNIA_UPDATE_URL "http://192.168.1.10:8080/voramnia/"
#endif
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
#include "wifi_credentials.h"
#include "graphics.h"
#include "native_preboot.h"
#include "native_update_store.h"
#include "persist_update.h"
#endif

#if defined(VORAMNIA_SIGNED_USB_UPDATE) || defined(VORAMNIA_8265_NET_UPDATE_LAB)
struct loaded_image { uint32_t revision; handle parent; struct system_table*s; handle device; };
struct efi_file {
 uint64_t revision;
 status (*open)(struct efi_file*,struct efi_file**,const uint16_t*,uint64_t,uint64_t);
 status (*close)(struct efi_file*);
 status (*delete_file)(struct efi_file*);
 status (*read)(struct efi_file*,size_t*,void*);
 status (*write)(struct efi_file*,size_t*,const void*);
 status (*get_position)(struct efi_file*,uint64_t*);
 status (*set_position)(struct efi_file*,uint64_t);
 status (*get_info)(struct efi_file*,const struct guid*,size_t*,void*);
 status (*set_info)(struct efi_file*,const struct guid*,size_t,void*);
 status (*flush)(struct efi_file*);
};
struct efi_fs { uint64_t revision; status (*root)(struct efi_fs*,struct efi_file**); };
struct efi_file_info_header {
 uint64_t size,file_size,physical_size;
 unsigned char times[48];
 uint64_t attributes;
};
struct efi_file_system_info {
 uint64_t size;
 unsigned char readonly;
 unsigned char pad[7];
 uint64_t volume_size,free_space;
 uint32_t block_size;
};
typedef status (*get_protocol_fn)(handle,const struct guid*,void**);
typedef status (*allocate_pool_fn)(unsigned,size_t,void**);
typedef status (*free_pool_fn)(void*);
typedef status (*wait_fn)(size_t,handle*,size_t*);
enum { BS_HANDLE_PROTOCOL=16 };
enum { MODE_READ=1, MODE_WRITE=2, ATTR_DIRECTORY=0x10, ATTR_ARCHIVE=0x20 };
#define MODE_CREATE 0x8000000000000000ULL
#define EFI_NOT_FOUND 0x800000000000000eULL
#define EFI_WRITE_PROTECTED 0x8000000000000008ULL
#define EFI_VOLUME_FULL 0x800000000000000bULL
#define EFI_ACCESS_DENIED 0x800000000000000fULL
static const struct guid loaded_id={0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_id={0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid file_info_id={0x09576e92,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_info_id={0x09576e93,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
_Static_assert(offsetof(struct loaded_image,device)==24,"Loaded Image ABI");
_Static_assert(offsetof(struct efi_file,write)==40,"EFI file write ABI");
_Static_assert(offsetof(struct efi_file,flush)==80,"EFI file flush ABI");
_Static_assert(sizeof(struct efi_file_info_header)==80,"EFI_FILE_INFO header ABI");
_Static_assert(offsetof(struct efi_file_system_info,free_space)==24,"EFI free space ABI");
_Static_assert(sizeof(struct efi_file_system_info)==40,"EFI file system info ABI");

struct efi_store {
 struct system_table*s;
 struct efi_file*root;
 uint64_t last_status;
 struct signed_update_io io;
};

static int ascii_path(const char*in,uint16_t out[128]){
 if(!in||!*in||in[0]=='/')return 0;
 size_t n=0;out[n++]='\\';
 for(size_t i=0;in[i];i++){
  unsigned char c=(unsigned char)in[i];
  if(c<32||c>126||c=='\\'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|')return 0;
  if(c=='/'){
   if(in[i+1]=='/'||(in[i+1]=='.'&&(in[i+2]==0||in[i+2]=='/'))||(i==1&&in[0]=='.'))return 0;
   if(i>=2&&in[i-1]=='.'&&in[i-2]=='.')return 0;
   c='\\';
  }
  if(n>=126)return 0;
  out[n++]=(uint16_t)c;
 }
 out[n]=0;
 return 1;
}

static int parent_directories(struct efi_store*st,const uint16_t path[128]){
 uint16_t parent[128];
 for(size_t end=1;path[end];end++)if(path[end]=='\\'){
  for(size_t i=0;i<=end;i++)parent[i]=path[i];
  parent[end]=0;
  struct efi_file*d=0;
  status r=st->root->open(st->root,&d,parent,MODE_READ,0);
  if(!EFI_ERROR(r)&&d){if(d->close)d->close(d);continue;}
  d=0;r=st->root->open(st->root,&d,parent,MODE_READ|MODE_WRITE|MODE_CREATE,ATTR_DIRECTORY);
  if(EFI_ERROR(r)||!d){if(EFI_ERROR(r))st->last_status=r;return 0;}
  if(d->close){status c=d->close(d);if(EFI_ERROR(c)){st->last_status=c;return 0;}}
 }
 return 1;
}

static int read_file(void*context,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct efi_store*st=context;uint16_t name[128];struct efi_file*file=0;
 if(!st||!st->root||!path||!buf||!got||!ascii_path(path,name))return -1;
 status r=st->root->open(st->root,&file,name,MODE_READ,0);
 if(EFI_ERROR(r))return r==EFI_NOT_FOUND?0:-1;
 if(!file)return -1;
 unsigned char info_buffer[1024];size_t info_size=sizeof info_buffer;
 r=file->get_info(file,&file_info_id,&info_size,info_buffer);
 if(EFI_ERROR(r)||info_size<sizeof(struct efi_file_info_header)){
  if(file->close)file->close(file);return -1;
 }
 struct efi_file_info_header*info=(struct efi_file_info_header*)info_buffer;
 if(info->attributes&ATTR_DIRECTORY){if(file->close)file->close(file);return -1;}
 if(info->file_size>cap){if(file->close)file->close(file);return -2;}
 size_t size=(size_t)info->file_size,read_size=size;
 if(read_size&&(EFI_ERROR(file->read(file,&read_size,buf))||read_size!=size)){
  if(file->close)file->close(file);return -1;
 }
 int closed=!file->close||!EFI_ERROR(file->close(file));
 *got=size;return closed?1:-1;
}

static int list_dir(void*context,const char*path,void(*visit)(void*,const char*),void*visit_ctx){
 struct efi_store*st=context;uint16_t name[128];struct efi_file*dir=0;
 if(!st||!st->root||!path||!visit||!ascii_path(path,name))return 0;
 status r=st->root->open(st->root,&dir,name,MODE_READ,0);
 if(EFI_ERROR(r))return r==EFI_NOT_FOUND?1:0;
 if(!dir)return 0;
 _Alignas(8) unsigned char buf[1024];
 int ok=1;
 for(;;){
  size_t size=sizeof buf;
  r=dir->read(dir,&size,buf);
  if(EFI_ERROR(r)||size>sizeof buf){ok=0;break;}
  if(!size)break;
  size_t off=0;
  while(off+sizeof(struct efi_file_info_header)<=size){
   struct efi_file_info_header*info=(struct efi_file_info_header*)(buf+off);
   if(info->size<sizeof *info||info->size>size-off){ok=0;break;}
   const unsigned char*raw=buf+off+sizeof *info;
   size_t max=(size_t)((info->size-sizeof *info)/2u);
   char entry[128];size_t n=0;int ended=0;
   for(size_t i=0;i<max;i++){
    uint16_t c=(uint16_t)raw[2*i]|((uint16_t)raw[2*i+1]<<8);
    if(!c){ended=1;break;}
    if(c<32||c>126||c=='/'||c=='\\'||n+1>=sizeof entry){ok=0;break;}
    entry[n++]=(char)c;
   }
   if(!ok||!ended){ok=0;break;}
   entry[n]=0;
   if(n&&!((n==1&&entry[0]=='.')||(n==2&&entry[0]=='.'&&entry[1]=='.')))
    visit(visit_ctx,entry);
   off+=info->size;
  }
  if(!ok)break;
 }
 if(dir->close&&EFI_ERROR(dir->close(dir)))ok=0;
 return ok;
}

static int write_file(void*context,const char*path,const unsigned char*buf,size_t len){
 struct efi_store*st=context;uint16_t name[128];
 if(!st||!st->root||!path||(!buf&&len)||!ascii_path(path,name))return 0;
 st->last_status=0;
 if(!parent_directories(st,name))return 0;
 struct efi_file*file=0;
 status r=st->root->open(st->root,&file,name,MODE_READ|MODE_WRITE,0);
 if(!EFI_ERROR(r)&&file){
  status d=file->delete_file(file);
  if(EFI_ERROR(d)){st->last_status=d;if(file->close)file->close(file);return 0;}
  file=0;
 }
 r=st->root->open(st->root,&file,name,MODE_READ|MODE_WRITE|MODE_CREATE,ATTR_ARCHIVE);
 if(EFI_ERROR(r)||!file){if(EFI_ERROR(r))st->last_status=r;return 0;}
 size_t offset=0;
 while(offset<len){
  size_t chunk=len-offset;
  status w=file->write(file,&chunk,(const unsigned char*)buf+offset);
  if(EFI_ERROR(w)||!chunk||chunk>len-offset){
   if(EFI_ERROR(w))st->last_status=w;
   if(file->close)file->close(file);return 0;
  }
  offset+=chunk;
 }
 int ok=1;status f=0;
 if(file->flush){f=file->flush(file);if(EFI_ERROR(f)){st->last_status=f;ok=0;}}
 if(file->close){f=file->close(file);if(EFI_ERROR(f)){st->last_status=f;ok=0;}}
 return ok;
}

static int sibling_path(const char*path,const char*suffix,char*out,size_t cap){
 if(!path||!suffix||!out||!cap)return 0;
 size_t n=0;
 while(path[n]){if(n+1>=cap)return 0;out[n]=path[n];n++;}
 for(size_t i=0;suffix[i];i++){if(n+1>=cap)return 0;out[n++]=suffix[i];}
 out[n]=0;return 1;
}
static int delete_path(struct efi_store*st,const char*path){
 uint16_t name[128];struct efi_file*file=0;
 if(!st||!st->root||!path||!ascii_path(path,name))return 0;
 st->last_status=0;
 status r=st->root->open(st->root,&file,name,MODE_READ|MODE_WRITE,0);
 if(EFI_ERROR(r)||!file){if(EFI_ERROR(r)&&r!=EFI_NOT_FOUND)st->last_status=r;return r==EFI_NOT_FOUND?1:0;}
 status d=file->delete_file(file);
 if(EFI_ERROR(d)){st->last_status=d;if(file->close)file->close(file);return 0;}
 return 1;
}
static int path_exists(struct efi_store*st,const char*path,int*exists){
 uint16_t name[128];struct efi_file*file=0;
 if(!exists||!st||!st->root||!path||!ascii_path(path,name))return 0;
 *exists=0;
 status r=st->root->open(st->root,&file,name,MODE_READ,0);
 if(EFI_ERROR(r)||!file)return r==EFI_NOT_FOUND?1:0;
 if(file->close&&EFI_ERROR(file->close(file)))return 0;
 *exists=1;return 1;
}
static int rename_path(struct efi_store*st,const char*src_path,const char*dst_path){
 uint16_t src[128];struct efi_file*file=0;
 if(!st||!st->root||!src_path||!dst_path||!ascii_path(src_path,src))return 0;
 st->last_status=0;
 status r=st->root->open(st->root,&file,src,MODE_READ|MODE_WRITE,0);
 if(EFI_ERROR(r)||!file){if(EFI_ERROR(r))st->last_status=r;return 0;}
 unsigned char info[512];size_t info_size=sizeof info;
 r=file->get_info(file,&file_info_id,&info_size,info);
 if(EFI_ERROR(r)||info_size<sizeof(struct efi_file_info_header)||info_size>sizeof info){
  if(file->close)file->close(file);return 0;
 }
 const char*base=dst_path;for(const char*p=dst_path;*p;p++)if(*p=='/')base=p+1;
 uint16_t name[64];size_t n=0;
 while(base[n]){
  unsigned char c=(unsigned char)base[n];
  if(n+1>=sizeof name/sizeof name[0]||c<32||c>126||c=='\\'||c=='/'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|'){
   if(file->close)file->close(file);return 0;
  }
  name[n]=(uint16_t)c;n++;
 }
 if(!n){if(file->close)file->close(file);return 0;}
 name[n]=0;
 const size_t need=sizeof(struct efi_file_info_header)+(n+1)*sizeof(uint16_t);
 if(need>sizeof info){if(file->close)file->close(file);return 0;}
 struct efi_file_info_header*head=(struct efi_file_info_header*)info;
 head->size=need;
 unsigned char*dst=info+sizeof(struct efi_file_info_header);
 for(size_t i=0;i<=n;i++){dst[2*i]=(unsigned char)(name[i]&255);dst[2*i+1]=(unsigned char)(name[i]>>8);}
 r=file->set_info(file,&file_info_id,need,info);
 if(EFI_ERROR(r))st->last_status=r;
 int closed=!file->close||!EFI_ERROR(file->close(file));
 return !EFI_ERROR(r)&&closed;
}
static int file_matches(struct efi_store*st,const char*path,const unsigned char*buf,size_t len){
 uint16_t name[128];struct efi_file*file=0;unsigned char info[1024];size_t info_size=sizeof info;
 if(!st||!st->root||!path||(!buf&&len)||!ascii_path(path,name))return 0;
 if(EFI_ERROR(st->root->open(st->root,&file,name,MODE_READ,0))||!file)return 0;
 if(EFI_ERROR(file->get_info(file,&file_info_id,&info_size,info))||info_size<sizeof(struct efi_file_info_header)){
  if(file->close)file->close(file);return 0;
 }
 struct efi_file_info_header*head=(struct efi_file_info_header*)info;
 if(head->file_size!=len){if(file->close)file->close(file);return 0;}
 unsigned char chunk[512];size_t offset=0;int ok=1;
 while(offset<len){
  size_t want=len-offset<sizeof chunk?len-offset:sizeof chunk,got=want;
  if(EFI_ERROR(file->read(file,&got,chunk))||got!=want){ok=0;break;}
  for(size_t i=0;i<got;i++)if(chunk[i]!=buf[offset+i]){ok=0;break;}
  if(!ok)break;
  offset+=got;
 }
 if(file->close&&EFI_ERROR(file->close(file)))ok=0;
 return ok;
}
static int replace_file(void*context,const char*path,const unsigned char*buf,size_t len){
 struct efi_store*st=context;
 if(!st||!st->root||!path||(!buf&&len))return 0;
 char temp[180],backup[180];
 if(!sibling_path(path,".TMP",temp,sizeof temp)||!sibling_path(path,".OLD",backup,sizeof backup))return 0;
 if(!write_file(context,temp,buf,len)){delete_path(st,temp);return 0;}
 if(!file_matches(st,temp,buf,len)){delete_path(st,temp);return 0;}
 int existed=0;
 if(!path_exists(st,path,&existed)){delete_path(st,temp);return 0;}
 if(!delete_path(st,backup)){delete_path(st,temp);return 0;}
 if(existed&&!rename_path(st,path,backup)){delete_path(st,temp);return 0;}
 if(!rename_path(st,temp,path)){
  if(existed)rename_path(st,backup,path);
  delete_path(st,temp);return 0;
 }
 if(existed&&!delete_path(st,backup))
  (void)delete_path(st,backup); /* Activation is already verified; cleanup is best effort. */
 return 1;
}
static int rename_record(struct efi_store*st,const char*from,const char*to){
 if(!st||!st->root||!from||!*from||!to||!*to)return 0;
 char old[180];
 if(!sibling_path(to,".OLD",old,sizeof old))return 0;
 int existed=0;
 if(!path_exists(st,to,&existed))return 0;
 if(!delete_path(st,old))return 0;
 if(existed&&!rename_path(st,to,old))return 0;
 if(!rename_path(st,from,to)){
  if(existed)rename_path(st,old,to);
  return 0;
 }
 if(existed&&!delete_path(st,old))(void)delete_path(st,old);
 return 1;
}
static int delete_file_cb(void*context,const char*path){
 return delete_path((struct efi_store*)context,path);
}
static int rename_file_cb(void*context,const char*from,const char*to){
 return rename_record((struct efi_store*)context,from,to);
}

static int free_bytes(void*context,uint64_t*out){
 struct efi_store*st=context;if(!st||!st->root||!out)return 0;
 unsigned char buffer[512];size_t size=sizeof buffer;
 status r=st->root->get_info(st->root,&fs_info_id,&size,buffer);
 if(EFI_ERROR(r)||size<sizeof(struct efi_file_system_info))return 0;
 struct efi_file_system_info*info=(struct efi_file_system_info*)buffer;
 *out=info->readonly?0:info->free_space;return 1;
}
static int store_state(void*context,const char*path){
 struct efi_store*st=context;
 (void)path;
 if(!st||!st->root)return 0;
 unsigned char buffer[512];size_t size=sizeof buffer;
 status r=st->root->get_info(st->root,&fs_info_id,&size,buffer);
 if(EFI_ERROR(r)||size<sizeof(struct efi_file_system_info))return 0;
 struct efi_file_system_info*info=(struct efi_file_system_info*)buffer;
 return info->readonly?2:0;
}
static int io_failure_reason(void*context,const char*path){
 struct efi_store*st=context;
 (void)path;
 if(!st)return 0;
 if(st->last_status==EFI_VOLUME_FULL)return 1;
 if(st->last_status==EFI_WRITE_PROTECTED||st->last_status==EFI_ACCESS_DENIED)return 2;
 return 0;
}

static int store_open(struct efi_store*st,handle image,struct system_table*s){
 if(!st||!image||!s||!s->boot)return 0;
 st->s=s;st->root=0;
 get_protocol_fn get=(get_protocol_fn)s->boot->fn[BS_HANDLE_PROTOCOL];
 if(!get)return 0;
 struct loaded_image*l=0,*parent=0;
 if(get(image,&loaded_id,(void**)&l)||!l||!l->device)return 0;
 handle device=l->device;
 if(l->parent&&!get(l->parent,&loaded_id,(void**)&parent)&&parent&&parent->device){
  if(device!=parent->device)return 0;
  device=parent->device;
 }
 struct efi_fs*fs=0;
 if(get(device,&fs_id,(void**)&fs)||!fs||!fs->root||fs->root(fs,&st->root)||!st->root)return 0;
 st->io.ctx=st;st->io.read_file=read_file;st->io.write_file=write_file;
 st->io.replace_file=replace_file;st->io.free_bytes=free_bytes;
 st->io.rename_file=rename_file_cb; st->last_status=0;
 st->io.delete_file=delete_file_cb;
 st->io.list_dir=list_dir;
 st->io.store_state=store_state;
 st->io.io_failure_reason=io_failure_reason;
 return 1;
}
static void store_close(struct efi_store*st){
 if(st&&st->root){if(st->root->close)st->root->close(st->root);st->root=0;}
}

#ifdef VORAMNIA_8265_NET_UPDATE_LAB
_Static_assert(sizeof(((struct boot_info*)0)->update_url)==WIFI_UPDATE_URL_MAX,"update URL buffer");
int efi_update_url_load(handle image,struct system_table*s,char*out,size_t cap,uint8_t*status){
 if(status)*status=WU_BAD_URL;
 if(!out||cap<WIFI_UPDATE_URL_MAX)return 0;
 out[0]=0;
 unsigned char raw[WIFI_UPDATE_URL_MAX+2];
 size_t file_len=0;
 int have_file=0;
 struct efi_store store;
 if(!store_open(&store,image,s))return 0;
 size_t got=0;
 const int r=read_file(&store,"VORAMNIA/UPDATE.URL",raw,sizeof raw,&got);
 store_close(&store);
 if(r==1){
  for(size_t i=0;i<got;i++)if(!raw[i])return 0;
  size_t len=got;
  if(len&&raw[len-1]=='\n'){
   len--;
   if(len&&raw[len-1]=='\r')len--;
  }
  if(!len||len>=WIFI_UPDATE_URL_MAX)return 0;
  file_len=len;have_file=1;
 }else if(r!=0)return 0;
 char candidate[WIFI_UPDATE_URL_MAX];
 size_t len=0;
 if(have_file){
  for(size_t i=0;i<file_len;i++)candidate[i]=(char)raw[i];
  len=file_len;
 }else{
  const char*fallback=VORAMNIA_UPDATE_URL;
  while(fallback&&fallback[len]){
   if(len+1>=WIFI_UPDATE_URL_MAX)return 0;
   candidate[len]=fallback[len];len++;
  }
  if(!len)return 0;
 }
 candidate[len]=0;
 struct wifi_update_url parsed;
 uint8_t parsed_status=WU_BAD_URL;
 if(!wifi_update_parse_url(candidate,&parsed,&parsed_status)){
  if(status)*status=parsed_status?parsed_status:WU_BAD_URL;
  return 0;
 }
 for(size_t i=0;i<=len;i++)out[i]=candidate[i];
 if(status)*status=WU_IDLE;
 return 1;
}
#endif

struct input_key { uint16_t scan,unicode; };
struct text_in { void *reset; status (*read)(struct text_in*,struct input_key*); handle wait_for_key; };
#ifdef VORAMNIA_SIGNED_USB_UPDATE
static void say(struct system_table*s,const uint16_t*t){
 if(s&&s->conout&&s->conout->output)s->conout->output(s->conout,t);
}
static void say_ascii(struct system_table*s,const char*t){
 uint16_t line[128];size_t n=0;
 if(!t)return;
 while(*t&&n+2<sizeof line/sizeof line[0])line[n++]=(unsigned char)*t++;
 line[n++]='\r';line[n++]='\n';line[n]=0;say(s,line);
}
static void append_uint(char*out,size_t cap,size_t*pos,uint32_t v){
 char digits[10];unsigned n=0;
 do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);
 while(n&&*pos+1<cap)out[(*pos)++]=digits[--n];
}
static void say_report(struct system_table*s,const struct signed_update_report*r){
 char line[128];size_t p=0;
 const char*text="ACTIVE ";
 for(size_t i=0;text[i]&&p+1<sizeof line;i++)line[p++]=text[i];
 append_uint(line,sizeof line,&p,r->active_version);
 text="  FACTORY ";for(size_t i=0;text[i]&&p+1<sizeof line;i++)line[p++]=text[i];
 append_uint(line,sizeof line,&p,r->factory_version);
 text="  CANDIDATE ";for(size_t i=0;text[i]&&p+1<sizeof line;i++)line[p++]=text[i];
 append_uint(line,sizeof line,&p,r->version);
 line[p]=0;say_ascii(s,line);
 say_ascii(s,signed_update_status_text(r->status));
}
static int wait_key(struct system_table*s,struct input_key*out){
 struct text_in*in=(struct text_in*)s->conin;if(!in||!in->read||!out)return 0;
 if(in->wait_for_key&&s->boot&&s->boot->fn[9]){
  handle events[1]={in->wait_for_key};size_t index=0;
  if(EFI_ERROR(((wait_fn)s->boot->fn[9])(1,events,&index)))return 0;
 }
 return !EFI_ERROR(in->read(in,out));
}
#endif

#ifdef VORAMNIA_SIGNED_USB_UPDATE
void efi_signed_update_screen(handle image,struct system_table*s){
 if(!s||!s->boot){return;}
 say(s,L"\r\nVORAMNIA SIGNED USB UPDATE 1\r\n");
 say(s,L"Local owner action only. No automatic download or install.\r\n");
 struct efi_store store;
 if(!store_open(&store,image,s)){
  say(s,L"UPDATE STORAGE UNAVAILABLE. NOTHING WRITTEN.\r\n");return;
 }
 unsigned char*workspace=0;
 allocate_pool_fn alloc=(allocate_pool_fn)s->boot->fn[5];
 free_pool_fn release=(free_pool_fn)s->boot->fn[6];
 if(!alloc||!release||EFI_ERROR(alloc(4,SIGNED_UPDATE_WORKSPACE_SIZE,(void**)&workspace))||!workspace){
  say(s,L"UPDATE WORKSPACE UNAVAILABLE. NOTHING WRITTEN.\r\n");
  store_close(&store);return;
 }
 for(;;){
  struct signed_update_report report;
  signed_update_inspect(&store.io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
  say(s,L"\r\n");
  say_report(s,&report);
  say(s,L"S: VERIFY AND STAGE INCOMING PACKAGE\r\n");
  say(s,L"A: APPLY STAGED PACKAGE (THEN Y)\r\n");
  say(s,L"R: RESTORE FACTORY TRIAL 10 (THEN Y)\r\n");
  say(s,L"ESC: BACK\r\n");
  struct input_key key={0,0};
  if(!wait_key(s,&key)){say(s,L"INPUT UNAVAILABLE. NOTHING CHANGED.\r\n");break;}
  if(key.scan==0x17)break;
  if(key.scan)continue;
  char ch=(char)key.unicode;
  if(ch>='a'&&ch<='z')ch=(char)(ch-'a'+'A');
  if(ch=='S'){
   enum signed_update_status st=signed_update_stage(&store.io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
   say_ascii(s,signed_update_status_text(st));
   if(st==SU_STAGED)say(s,L"Press A, then Y, to apply this signed package.\r\n");
  }else if(ch=='A'){
   if(report.status!=SU_OK||!report.sha[0]){
    say(s,L"No verified incoming package. Press S first.\r\n");continue;
   }
   char sha[65];for(unsigned i=0;i<=64;i++)sha[i]=report.sha[i];
   say(s,L"Confirm apply. Press Y; any other key cancels.\r\n");
   struct input_key confirm={0,0};
   if(!wait_key(s,&confirm)||confirm.scan||(confirm.unicode!='y'&&confirm.unicode!='Y')){
    say(s,L"Apply canceled. Nothing changed.\r\n");continue;
   }
   enum signed_update_status st=signed_update_apply(&store.io,sha,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
   say_ascii(s,signed_update_status_text(st));
  }else if(ch=='R'){
   say(s,L"Confirm factory Trial 10 restore. Press Y; any other key cancels.\r\n");
   struct input_key confirm={0,0};
   if(!wait_key(s,&confirm)||confirm.scan||(confirm.unicode!='y'&&confirm.unicode!='Y')){
    say(s,L"Restore canceled. Nothing changed.\r\n");continue;
   }
   enum signed_update_status st=signed_update_rollback(&store.io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
   say_ascii(s,signed_update_status_text(st));
  }else say(s,L"Unknown key. Nothing changed.\r\n");
 }
 release(workspace);
 store_close(&store);
}
#endif

#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
struct pending_update {
 unsigned char manifest[SIGNED_UPDATE_MANIFEST_SIZE];
 unsigned char sig[SIGNED_UPDATE_SIGNATURE_SIZE];
 const unsigned char *payload;
 size_t manifest_len,sig_len,payload_len;
 int ready;
};
static struct pending_update pending_update;
static int pending_stage_cb(void *ctx,const unsigned char *manifest,size_t manifest_len,
 const unsigned char *sig,size_t sig_len,const unsigned char *payload,size_t payload_len,
 struct signed_update_report *report){
 struct pending_update *p=ctx;
 if(!p||!manifest||!sig||!payload||!report)return SU_IO_ERROR;
 p->ready=0;
 if(manifest_len!=SIGNED_UPDATE_MANIFEST_SIZE||sig_len!=SIGNED_UPDATE_SIGNATURE_SIZE){
  report->status=SU_INVALID_MANIFEST;return SU_INVALID_MANIFEST;
 }
 if(!payload_len||payload_len>SIGNED_UPDATE_PAYLOAD_LIMIT){
  report->status=SU_BAD_SIZE;return SU_BAD_SIZE;
 }
 for(size_t i=0;i<manifest_len;i++)p->manifest[i]=manifest[i];
 for(size_t i=0;i<sig_len;i++)p->sig[i]=sig[i];
 p->payload=payload;p->manifest_len=manifest_len;p->sig_len=sig_len;p->payload_len=payload_len;
 p->ready=1;
 report->status=SU_STAGED;
 return SU_STAGED;
}
static enum signed_update_status persist_failure_status(enum persist_update_status ps){
 switch(ps){
 case PU_TOO_LARGE:return SU_STAGE_TOO_LARGE;
 case PU_SHORT_WRITE:return SU_STAGE_SHORT_WRITE;
 case PU_READBACK_MISMATCH:return SU_STAGE_READBACK_MISMATCH;
 case PU_BAD_CHECKSUM:return SU_STAGE_BAD_CHECKSUM;
 case PU_TRUNCATED:return SU_STAGE_TRUNCATED;
 case PU_BAD_HEADER:return SU_STAGE_BAD_HEADER;
 case PU_NOT_STAGED:return SU_NOT_STAGED;
 case PU_IO_ERROR:return SU_IO_ERROR;
 case PU_NO_SPACE:return SU_NO_SPACE;
 case PU_STAGING_READ_ONLY:return SU_IO_ERROR;
 default:return SU_IO_ERROR;
 }
}
static enum signed_update_status efi_persist_pending(struct efi_store *store,unsigned char *workspace,
 struct pending_update *p,struct signed_update_report *report){
 if(!store||!workspace||!p||!report||!p->ready||!p->payload)return SU_NOT_STAGED;
 if(!write_file(store,"VORAMNIA/INCOMING/manifest.bin",p->manifest,p->manifest_len))return SU_IO_ERROR;
 if(!write_file(store,"VORAMNIA/INCOMING/manifest.sig",p->sig,p->sig_len))return SU_IO_ERROR;
 enum persist_update_status ps=persist_update_write(&store->io,PERSIST_UPDATE_STAGING_PATH,
  p->payload,p->payload_len,workspace,PERSIST_UPDATE_WORKSPACE_SIZE);
 if(ps!=PU_OK)return persist_failure_status(ps);
 ps=persist_update_apply(&store->io,PERSIST_UPDATE_STAGING_PATH,"VORAMNIA/INCOMING/BOOTX64.EFI",
  workspace,PERSIST_UPDATE_WORKSPACE_SIZE,0);
 if(ps!=PU_APPLIED)return persist_failure_status(ps);
 return signed_update_stage(&store->io,workspace,PERSIST_UPDATE_WORKSPACE_SIZE,report);
}
static int efi_fetch_credentials(struct system_table *s,struct boot_info *b,struct wifi_credentials *creds){
 if(!s||!b||!creds)return 0;
 wifi_credentials_init(creds);
 draw_wifi_credentials_prompt(b,creds);
 for(;;){
  struct input_key key={0,0};
  if(!wait_key(s,&key)){wifi_credentials_destroy(creds);return 0;}
  if(key.scan==0x17){wifi_credentials_destroy(creds);return 0;}
  if(key.scan)continue;
  enum wifi_cred_result r=wifi_credentials_unicode(creds,key.unicode);
  draw_wifi_credentials_prompt(b,creds);
  if(r==WIFI_CRED_ACCEPT&&creds->field==WIFI_CRED_FIELD_READY)return 1;
  if(r==WIFI_CRED_CANCEL){wifi_credentials_destroy(creds);return 0;}
 }
}
static int efi_fetch_action(struct system_table *s,struct boot_info *b){
 if(!s||!b)return 0;
 draw_persist_update_prompt(b);
 for(;;){
  struct input_key key={0,0};
  if(!wait_key(s,&key))return 0;
  if(key.scan==0x17)return 0;
  if(key.scan)continue;
  if(key.unicode=='\r'||key.unicode=='\n')return 0;
  if(key.unicode=='f'||key.unicode=='F')return 1;
 }
}
static int efi_refresh_map(struct system_table *s,struct boot_info *b,void *buf,size_t cap,struct boot_info *out){
 if(!s||!s->boot||!b||!buf||!out||!cap||cap>262144)return 0;
 *out=*b;
 map_fn get=(map_fn)s->boot->fn[4];
 if(!get)return 0;
 size_t len=cap,key=0,ds=0;uint32_t ver=0;
 if(EFI_ERROR(get(&len,buf,&key,&ds,&ver)))return 0;
 if(len>cap||ds<40||!len||len%ds||ver!=1)return 0;
 out->memory_map=buf;out->map_size=len;out->descriptor_size=ds;out->descriptor_version=ver;
 return 1;
}
int efi_network_update_screen(handle image,struct system_table *s,struct boot_info *b){
 if(!s||!s->boot||!b)return 0;
 say(s,L"\r\nVORAMNIA WIFI LAB 43\r\n");
 say(s,L"Manual Wi-Fi signed update. No automatic download or install.\r\n");
 struct efi_store store;
 if(!store_open(&store,image,s)){
  say(s,L"UPDATE STORAGE UNAVAILABLE. NOTHING WRITTEN.\r\n");return 0;
 }
 allocate_pool_fn alloc=(allocate_pool_fn)s->boot->fn[5];
 free_pool_fn release=(free_pool_fn)s->boot->fn[6];
 unsigned char *workspace=0;
 if(!alloc||!release||EFI_ERROR(alloc(4,PERSIST_UPDATE_WORKSPACE_SIZE,(void**)&workspace))||!workspace){
  say(s,L"UPDATE WORKSPACE UNAVAILABLE. NOTHING WRITTEN.\r\n");
  store_close(&store);return 0;
 }
 size_t boot_len=0;
 enum persist_update_status selfcheck_st=PU_SC_CLEAN;
 const enum persist_update_status boot_st=persist_update_boot_report(&store.io,"VORAMNIA/INCOMING/BOOTX64.EFI",
  workspace,PERSIST_UPDATE_WORKSPACE_SIZE,&boot_len,&selfcheck_st);
 if(boot_st==PU_RESTORED_PREV)say(s,L"PREVIOUS UPDATE RESTORED AFTER TARGET CHECK FAILED.\r\n");
 else if(boot_st==PU_STATE_MISMATCH)say(s,L"STAGING STATE MISMATCH - TARGET AND BACKUP UNCHANGED.\r\n");
 else if(boot_st==PU_NO_SPACE)say(s,L"STAGING STORE FULL - TARGET AND BACKUP UNCHANGED.\r\n");
 else if(boot_st==PU_STAGING_READ_ONLY)say(s,L"STAGING READ-ONLY - CURRENT TARGET UNCHANGED.\r\n");
 else if(boot_st==PU_ROLLED_BACK)say(s,L"ROLLBACK REQUEST COMPLETED - PREVIOUS UPDATE RESTORED.\r\n");
 else if(boot_st==PU_ROLLBACK_NO_BACKUP||boot_st==PU_ROLLBACK_BACKUP_MISMATCH||
         boot_st==PU_ROLLBACK_BAD_REQUEST||boot_st==PU_ROLLBACK_OLD_FORMAT||
         boot_st==PU_ROLLBACK_CURRENT)
  say(s,L"ROLLBACK REQUEST REFUSED - TARGET AND BACKUP UNCHANGED.\r\n");
 {
  char line[96];size_t p=0;
  const char*prefix="STAGING SELF-CHECK: ";
  for(size_t i=0;prefix[i]&&p+1<sizeof line;i++)line[p++]=prefix[i];
  const char*code=persist_update_status_code_name(selfcheck_st);
  for(size_t i=0;code[i]&&p+1<sizeof line;i++)line[p++]=code[i];
  line[p]=0;
  say_ascii(s,line);
 }
 static _Alignas(16) unsigned char preboot_map[262144];
 int changed=0,have_key=0;
 struct input_key key={0,0};
 for(;;){
  struct signed_update_report report;
  signed_update_inspect(&store.io,workspace,PERSIST_UPDATE_WORKSPACE_SIZE,&report);
  if(!have_key){
   say(s,L"\r\n");
   say_report(s,&report);
   say(s,L"F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)\r\n");
   say(s,L"A: APPLY STAGED PACKAGE (THEN Y)\r\n");
   say(s,L"R: RESTORE FACTORY TRIAL 10 (THEN Y)\r\n");
   say(s,L"ESC: BACK TO BOOT MENU\r\n");
   if(!wait_key(s,&key)){say(s,L"INPUT UNAVAILABLE. NOTHING CHANGED.\r\n");break;}
  }
  have_key=0;
  if(key.scan==0x17)break;
  if(key.scan)continue;
  char ch=(char)key.unicode;
  if(ch>='a'&&ch<='z')ch=(char)(ch-'a'+'A');
  if(ch=='F'){
   if(!b->wlan_firmware){
    say(s,L"8265 FIRMWARE MISSING OR HASH FAILED ON THIS USB. NOTHING FETCHED.\r\n");continue;
   }
   uint8_t url_status=b->update_url_status;
   if(url_status==WU_IDLE&&!b->update_url[0])url_status=WU_BAD_URL;
   if(url_status!=WU_IDLE){
    struct native_init_report init=(struct native_init_report){0};
    init.update_status=url_status;
    init.update_stage=WU_STAGE_URL;
    char line[INIT_REPORT_LEN];
    native_init_text(&init,line);
    say_ascii(s,line);
    say_ascii(s,native_init_update_detail(&init));
    say(s,L"Nothing changed the active boot file or factory copy.\r\n");
    draw_native_init(b,&init);
    if(!wait_key(s,&key)){say(s,L"INPUT UNAVAILABLE. NOTHING CHANGED.\r\n");break;}
    have_key=1;continue;
   }
   struct wifi_credentials creds;
   if(!efi_fetch_credentials(s,b,&creds)){
    say(s,L"Wi-Fi update canceled. Nothing fetched.\r\n");continue;
   }
   if(!efi_fetch_action(s,b)){
    wifi_credentials_destroy(&creds);
    say(s,L"Wi-Fi update canceled. Nothing fetched.\r\n");continue;
   }
   struct boot_info local;
   if(!efi_refresh_map(s,b,preboot_map,sizeof preboot_map,&local)){
    wifi_credentials_destroy(&creds);
    say(s,L"MEMORY MAP UNAVAILABLE. NOTHING FETCHED.\r\n");continue;
   }
   pending_update.ready=0;
   struct wifi_update_request req;
   req.url=b->update_url;req.local_ip=0;
   req.payload=native_update_payload();req.payload_cap=native_update_payload_cap();
   req.stage=pending_stage_cb;req.stage_ctx=&pending_update;
   struct native_init_report init;
   native_preboot_update_run(&local,&creds,&req,&init);
   const int quarantine=native_init_quarantined(&init);
   wifi_credentials_destroy(&creds);
   struct signed_update_report su;
   if(init.update_status==WU_STAGED&&!quarantine&&init.result==IWL_BOOT_JOIN_ACTIVE_DONE){
    if(!pending_update.ready){
     init.update_status=WU_STORE_ERROR;init.update_stage=SU_NOT_STAGED;
    }else{
     const enum signed_update_status pst=efi_persist_pending(&store,workspace,&pending_update,&su);
     if(pst==SU_STAGED){init.update_status=WU_STAGED;init.update_stage=SU_STAGED;}
     else if(pst==SU_IO_ERROR||pst==SU_NO_SPACE){init.update_status=WU_STORE_ERROR;init.update_stage=(uint8_t)pst;}
     else{init.update_status=WU_VERIFY_REFUSED;init.update_stage=(uint8_t)pst;}
    }
   }else if(init.update_status==WU_STAGED){
    init.update_status=WU_STORE_ERROR;init.update_stage=SU_NOT_STAGED;
   }
   pending_update.ready=0;
   if(quarantine){init.update_status=WU_NO_ACTION;init.update_stage=0;}
   const int staged=init.update_status==WU_STAGED&&!native_init_quarantined(&init);
   char line[INIT_REPORT_LEN];native_init_text(&init,line);
   say_ascii(s,line);
   say_ascii(s,native_init_update_detail(&init));
   if(staged)
    say(s,L"Signed package staged on this USB. Press A, then Y, to apply. Factory Trial 10 is unchanged.\r\n");
   else
    say(s,L"Nothing changed the active boot file or factory copy.\r\n");
   draw_native_init(b,&init);
   if(native_init_quarantined(&init)){
    say(s,L"DMA STOP UNCERTAIN. POWER OFF REQUIRED. NO USB WRITE.\r\n");
    __asm__ volatile("cli":::"memory");
    for(;;)__asm__ volatile("hlt":::"memory");
   }
   if(!wait_key(s,&key)){say(s,L"INPUT UNAVAILABLE. NOTHING CHANGED.\r\n");break;}
   have_key=1;
   continue;
  }else if(ch=='A'){
   if(report.status!=SU_OK||!report.sha[0]){say(s,L"No verified staged package. Press F first.\r\n");continue;}
   char sha[65];for(unsigned i=0;i<=64;i++)sha[i]=report.sha[i];
   say(s,L"Confirm apply. Press Y; any other key cancels.\r\n");
   struct input_key confirm={0,0};
   if(!wait_key(s,&confirm)||confirm.scan||(confirm.unicode!='y'&&confirm.unicode!='Y')){
    say(s,L"Apply canceled. Nothing changed.\r\n");continue;
   }
      const enum signed_update_status st=signed_update_apply(&store.io,sha,workspace,PERSIST_UPDATE_WORKSPACE_SIZE,&report);
   say_ascii(s,signed_update_status_text(st));
   if(st==SU_APPLIED){say(s,L"SIGNED UPDATE APPLIED. POWER OFF TO BOOT IT.\r\n");changed=1;break;}
  }else if(ch=='R'){
   say(s,L"Confirm factory Trial 10 restore. Press Y; any other key cancels.\r\n");
   struct input_key confirm={0,0};
   if(!wait_key(s,&confirm)||confirm.scan||(confirm.unicode!='y'&&confirm.unicode!='Y')){
    say(s,L"Restore canceled. Nothing changed.\r\n");continue;
   }
   const enum signed_update_status st=signed_update_rollback(&store.io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
   say_ascii(s,signed_update_status_text(st));
   if(st==SU_ROLLED_BACK){say(s,L"FACTORY TRIAL 10 RESTORED. POWER OFF TO BOOT IT.\r\n");changed=1;break;}
  }else say(s,L"Unknown key. Nothing changed.\r\n");
 }
 release(workspace);
 store_close(&store);
 return changed;
}
#endif

#ifdef VORAMNIA_8265_NET_UPDATE_LAB
static size_t text_len(const char*s){size_t n=0;while(s&&s[n])n++;return n;}
static void text_copy(char*d,const char*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}
static int path_join(char*out,size_t cap,const char*a,const char*b,const char*c){
 size_t p=0;
 const char*parts[3]={a,b,c};
 for(unsigned k=0;k<3;k++){
  if(!parts[k])continue;
  const size_t n=text_len(parts[k]);
  if(p&&out[p-1]!='/'){if(p+1>=cap)return 0;out[p++]='/';}
  if(p+n>=cap)return 0;
  text_copy(out+p,parts[k],n);p+=n;
 }
 out[p]=0;return 1;
}
static int bytes_equal(const char*a,const char*b,size_t n){
 for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;
}
static void hex_encode(const unsigned char in[32],char out[65]){
 static const char digits[]="0123456789abcdef";
 for(unsigned i=0;i<32;i++){out[2*i]=digits[in[i]>>4];out[2*i+1]=digits[in[i]&15];}
 out[64]=0;
}
static int read_exact(struct efi_store*st,const char*path,unsigned char*buf,size_t want){
 size_t got=0;
 return read_file(st,path,buf,want,&got)==1&&got==want;
}
static int read_payload(struct efi_store*st,const char*path,unsigned char*buf,size_t cap,size_t*got){
 size_t n=0;
 if(read_file(st,path,buf,cap,&n)!=1||!n||n>cap)return 0;
 *got=n;return 1;
}
int efi_update_snapshot(handle image,struct system_table*s,struct update_snapshot*out){
 if(!out)return 0;
 volatile unsigned char*z=(volatile unsigned char*)out;
 for(size_t i=0;i<sizeof *out;i++)z[i]=0;
 struct efi_store store;
 if(!store_open(&store,image,s))return 0;
 int ok=0;
 char path[176];
 unsigned char digest[32];
 size_t got=0;
 int r=read_file(&store,"VORAMNIA/OWNER.DER",out->trusted_key_der,SIGNED_UPDATE_KEY_SIZE,&got);
 if(r==1){
  if(got!=SIGNED_UPDATE_KEY_SIZE||!signed_update_validate_key(out->trusted_key_der,got))goto done;
  out->has_owner=1;
 }else if(r!=0)goto done;
 got=0;
 r=read_file(&store,"VORAMNIA/KEY.DER",out->factory_key_der,SIGNED_UPDATE_KEY_SIZE,&got);
 if(r!=1||got!=SIGNED_UPDATE_KEY_SIZE||!signed_update_validate_key(out->factory_key_der,got))goto done;
 if(!out->has_owner)for(size_t i=0;i<SIGNED_UPDATE_KEY_SIZE;i++)out->trusted_key_der[i]=out->factory_key_der[i];
 if(!read_exact(&store,"VORAMNIA/FACTORY.TXT",out->factory_marker,sizeof out->factory_marker))goto done;
 if(!signed_update_parse_factory(out->factory_marker,sizeof out->factory_marker,out->factory_sha))goto done;
 if(!read_payload(&store,"EFI/BOOT/BOOTX64.EFI",out->active_payload,sizeof out->active_payload,&out->active_len))goto done;
 update_sha256(out->active_payload,out->active_len,digest);hex_encode(digest,out->active_sha);
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->active_sha,"BOOTX64.EFI"))goto done;
 if(!read_payload(&store,path,out->active_payload,sizeof out->active_payload,&out->active_len))goto done;
 update_sha256(out->active_payload,out->active_len,digest);
 char check[65];hex_encode(digest,check);
 if(!bytes_equal(check,out->active_sha,64))goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->active_sha,"manifest.bin"))goto done;
 if(!read_exact(&store,path,out->active_manifest,sizeof out->active_manifest))goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->active_sha,"manifest.sig"))goto done;
 if(!read_exact(&store,path,out->active_sig,sizeof out->active_sig))goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->active_sha,"PIN.DER"))goto done;
 size_t pin_len=0;
 const int pin=read_file(&store,path,out->pin_der,sizeof out->pin_der,&pin_len);
 if(pin==1){
  if(pin_len!=SIGNED_UPDATE_KEY_SIZE||!signed_update_validate_key(out->pin_der,pin_len))goto done;
  out->has_pin=1;
 }else if(pin!=0)goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->factory_sha,"BOOTX64.EFI"))goto done;
 if(!read_payload(&store,path,out->factory_payload,sizeof out->factory_payload,&out->factory_len))goto done;
 update_sha256(out->factory_payload,out->factory_len,digest);hex_encode(digest,check);
 if(!bytes_equal(check,out->factory_sha,64))goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->factory_sha,"manifest.bin"))goto done;
 if(!read_exact(&store,path,out->factory_manifest,sizeof out->factory_manifest))goto done;
 if(!path_join(path,sizeof path,"VORAMNIA/VERSIONS",out->factory_sha,"manifest.sig"))goto done;
 if(!read_exact(&store,path,out->factory_sig,sizeof out->factory_sig))goto done;
 out->valid=1;ok=1;
done:
 store_close(&store);
 return ok;
}
#endif
#endif
