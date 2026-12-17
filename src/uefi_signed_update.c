#include "uefi_signed_update.h"
#include "signed_update.h"
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "update_snapshot.h"
#include "update_manifest.h"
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
enum { MODE_READ=1, MODE_WRITE=2, MODE_CREATE=4, ATTR_DIRECTORY=0x10, ATTR_ARCHIVE=0x20 };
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
  if(EFI_ERROR(r)||!d)return 0;
  if(d->close&&EFI_ERROR(d->close(d)))return 0;
 }
 return 1;
}

static int read_file(void*context,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct efi_store*st=context;uint16_t name[128];struct efi_file*file=0;
 if(!st||!st->root||!path||!buf||!got||!ascii_path(path,name))return -1;
 status r=st->root->open(st->root,&file,name,MODE_READ,0);
 if(EFI_ERROR(r)||!file)return 0;
 unsigned char info_buffer[1024];size_t info_size=sizeof info_buffer;
 r=file->get_info(file,&file_info_id,&info_size,info_buffer);
 if(EFI_ERROR(r)||info_size<sizeof(struct efi_file_info_header)){
  if(file->close)file->close(file);return -1;
 }
 struct efi_file_info_header*info=(struct efi_file_info_header*)info_buffer;
 if(info->file_size>cap){if(file->close)file->close(file);return -2;}
 size_t size=(size_t)info->file_size,read_size=size;
 if(read_size&&(EFI_ERROR(file->read(file,&read_size,buf))||read_size!=size)){
  if(file->close)file->close(file);return -1;
 }
 int closed=!file->close||!EFI_ERROR(file->close(file));
 *got=size;return closed?1:-1;
}

static int write_file(void*context,const char*path,const unsigned char*buf,size_t len){
 struct efi_store*st=context;uint16_t name[128];
 if(!st||!st->root||!path||(!buf&&len)||!ascii_path(path,name)||!parent_directories(st,name))return 0;
 struct efi_file*file=0;
 status r=st->root->open(st->root,&file,name,MODE_READ|MODE_WRITE,0);
 if(!EFI_ERROR(r)&&file){
  status d=file->delete_file(file);
  if(EFI_ERROR(d)){if(file->close)file->close(file);return 0;}
  file=0;
 }
 r=st->root->open(st->root,&file,name,MODE_READ|MODE_WRITE|MODE_CREATE,ATTR_ARCHIVE);
 if(EFI_ERROR(r)||!file)return 0;
 size_t offset=0;
 while(offset<len){
  size_t chunk=len-offset;
  status w=file->write(file,&chunk,(const unsigned char*)buf+offset);
  if(EFI_ERROR(w)||!chunk||chunk>len-offset){
   if(file->close)file->close(file);return 0;
  }
  offset+=chunk;
 }
 int ok=!file->flush||!EFI_ERROR(file->flush(file));
 if(file->close&&EFI_ERROR(file->close(file)))ok=0;
 return ok;
}

static int replace_file(void*context,const char*path,const unsigned char*buf,size_t len){
 /* UEFI Simple File System has no portable atomic rename. The staged and
  * factory copies stay intact; a torn activation is restored by rollback. */
 return write_file(context,path,buf,len);
}

static int free_bytes(void*context,uint64_t*out){
 struct efi_store*st=context;if(!st||!st->root||!out)return 0;
 unsigned char buffer[512];size_t size=sizeof buffer;
 status r=st->root->get_info(st->root,&fs_info_id,&size,buffer);
 if(EFI_ERROR(r)||size<sizeof(struct efi_file_system_info))return 0;
 struct efi_file_system_info*info=(struct efi_file_system_info*)buffer;
 *out=info->readonly?0:info->free_space;return 1;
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
 return 1;
}
static void store_close(struct efi_store*st){
 if(st&&st->root){if(st->root->close)st->root->close(st->root);st->root=0;}
}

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
static int hex_ok(const unsigned char*p,size_t n){
 for(size_t i=0;i<n;i++){
  const unsigned char c=p[i];
  if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return 0;
 }
 return 1;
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
 if(!read_exact(&store,"VORAMNIA/OWNER.DER",out->key_der,SIGNED_UPDATE_KEY_SIZE)){
  if(!read_exact(&store,"VORAMNIA/KEY.DER",out->key_der,SIGNED_UPDATE_KEY_SIZE))goto done;
 }else out->has_owner=1;
 if(!read_exact(&store,"VORAMNIA/FACTORY.TXT",out->factory_marker,sizeof out->factory_marker))goto done;
 if(out->factory_marker[14]!='\n'||out->factory_marker[79]!='\n')goto done;
 if(!hex_ok(out->factory_marker+15,64))goto done;
 text_copy(out->factory_sha,(const char*)out->factory_marker+15,64);out->factory_sha[64]=0;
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
 if(pin==1&&pin_len==SIGNED_UPDATE_KEY_SIZE)out->has_pin=1;
 else if(pin!=0)goto done;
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
