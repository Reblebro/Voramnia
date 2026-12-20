#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "uefi_signed_update.h"
#include "signed_update.h"
#include "update_snapshot.h"
#include "update_manifest.h"
#include "native_update_store.h"
#include "native_preboot.h"
#include "persist_update.h"
#include "monocypher-ed25519.h"

/* Host mock of the exact EFI_FILE_PROTOCOL/EFI_SIMPLE_FILE_SYSTEM_PROTOCOL
 * subset used by uefi_signed_update.c. It exercises the real UEFI store code,
 * including delete, create, SetInfo rename and write failures. */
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
struct file_info {
 uint64_t size,file_size,physical_size;
 unsigned char times[48];
 uint64_t attributes;
};
struct fs_info {
 uint64_t size;
 unsigned char readonly,pad[7];
 uint64_t volume_size,free_space;
 uint32_t block_size;
};
static const struct guid loaded_id={0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_id={0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid file_info_id={0x09576e92,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_info_id={0x09576e93,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
#define MODE_READ 1u
#define MODE_WRITE 2u
#define MODE_CREATE 0x8000000000000000ULL
#define ATTR_DIRECTORY 0x10u
#define ATTR_ARCHIVE 0x20u
#define EFI_NOT_FOUND 0x800000000000000eULL
#define EFI_UNSUPPORTED 0x8000000000000003ULL
#define ERR_STATUS (1ULL<<63)

enum { MAX_NODES=96, MAX_PATH=128, MAX_DATA=8192, MAX_HANDLES=32 };
struct node {
 int used,dir,readonly;
 uint16_t path[MAX_PATH];
 unsigned char data[MAX_DATA];
 size_t len;
};
struct mock_file {
 struct efi_file file;
 int node,used;
 size_t pos;
};
static struct node nodes[MAX_NODES];
static struct mock_file handles[MAX_HANDLES];
static struct mock_file root_handle;
static struct efi_fs mock_fs;
static struct loaded_image image;
static int fs_token;
static unsigned fail_writes;
static int fail_setinfo_at,setinfo_calls;
static int fail_delete_at=-1,delete_calls;
static int fail_open_node=-1;
static status fail_open_status=0;
static uint64_t mock_free_space;
static unsigned char mock_fs_readonly;
static unsigned mock_cred_accept,preboot_mode,preboot_calls;
static unsigned char factory_marker[80];
static unsigned char key_factory_pk[32],key_owner_pk[32],key_other_pk[32];
static unsigned char key_factory_sk[64],key_owner_sk[64],key_other_sk[64];
static unsigned char der_prefix[12]={0x30,0x2a,0x30,0x05,0x06,0x03,0x2b,0x65,0x70,0x03,0x21,0x00};
static unsigned char factory_payload[256],active_payload[256],candidate_payload[256];
static unsigned char factory_manifest[48],factory_sig[64],active_manifest[48],active_sig[64];
static unsigned char candidate_manifest[48],candidate_sig[64];
static char factory_sha[65],active_sha[65],candidate_sha[65];
static unsigned char factory_der[44],owner_der[44],other_der[44];

static int guid_equal(const struct guid*a,const struct guid*b){
 const unsigned char*x=(const unsigned char*)a,*y=(const unsigned char*)b;
 for(unsigned i=0;i<16;i++)if(x[i]!=y[i])return 0;
 return 1;
}
static int wide_equal(const uint16_t*a,const uint16_t*b){
 for(size_t i=0;;i++){if(a[i]!=b[i])return 0;if(!a[i])return 1;}
}
static size_t wide_len(const uint16_t*s){size_t n=0;while(s&&s[n])n++;return n;}
static void wide_copy(uint16_t*d,const uint16_t*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}
static int path_wide(const char*s,uint16_t out[MAX_PATH]){
 size_t n=0;out[n++]='\\';
 for(size_t i=0;s[i];i++){
  if(n+1>=MAX_PATH)return 0;
  out[n++]=(uint16_t)(s[i]=='/'?'\\':(unsigned char)s[i]);
 }
 out[n]=0;return 1;
}
static int node_index(const uint16_t path[MAX_PATH]){
 for(unsigned i=1;i<MAX_NODES;i++)if(nodes[i].used&&wide_equal(nodes[i].path,path))return (int)i;
 return -1;
}
static int node_path_index(const char*path){
 uint16_t w[MAX_PATH];assert(path_wide(path,w));return node_index(w);
}
static int put_file(const char*path,const unsigned char*data,size_t len){
 assert(len<=MAX_DATA);
 uint16_t w[MAX_PATH];assert(path_wide(path,w));
 int i=node_index(w);
 if(i<0){
  for(i=1;i<MAX_NODES;i++)if(!nodes[i].used)break;
  assert(i<MAX_NODES);
  memset(&nodes[i],0,sizeof nodes[i]);nodes[i].used=1;wide_copy(nodes[i].path,w,wide_len(w)+1);
 }
 nodes[i].dir=0;nodes[i].readonly=0;nodes[i].len=len;if(len)memcpy(nodes[i].data,data,len);
 return i;
}
static void mark_readonly(const char*path){
 int i=node_path_index(path);assert(i>0);nodes[i].readonly=1;
}
static int put_dir(const char*path,const unsigned char*data,size_t len){
 int i=put_file(path,data,len);assert(i>0);nodes[i].dir=1;return i;
}
static int node_bytes(const char*path,const unsigned char*data,size_t len){
 int i=node_path_index(path);
 if(i<0)return 0;
 return nodes[i].len==len&&(!len||!memcmp(nodes[i].data,data,len));
}
static void scan_no_temps(void){
 for(unsigned i=1;i<MAX_NODES;i++)if(nodes[i].used){
  for(size_t j=0;nodes[i].path[j];j++){
   uint16_t c=nodes[i].path[j];
   if(c=='.'&&nodes[i].path[j+1]=='T'&&nodes[i].path[j+2]=='M'&&nodes[i].path[j+3]=='P')assert(0);
   if(c=='.'&&nodes[i].path[j+1]=='O'&&nodes[i].path[j+2]=='L'&&nodes[i].path[j+3]=='D')assert(0);
  }
 }
}
static status f_open(struct efi_file*,struct efi_file**,const uint16_t*,uint64_t,uint64_t);
static status f_close(struct efi_file*);
static status f_delete(struct efi_file*);
static status f_read(struct efi_file*,size_t*,void*);
static status f_write(struct efi_file*,size_t*,const void*);
static status f_getpos(struct efi_file*,uint64_t*);
static status f_setpos(struct efi_file*,uint64_t);
static status f_getinfo(struct efi_file*,const struct guid*,size_t*,void*);
static status f_setinfo(struct efi_file*,const struct guid*,size_t,void*);
static status f_flush(struct efi_file*);
static void init_file_ops(struct efi_file*f){
 memset(f,0,sizeof *f);f->revision=0x00010000;
 f->open=f_open;f->close=f_close;f->delete_file=f_delete;
 f->read=f_read;f->write=f_write;f->get_position=f_getpos;
 f->set_position=f_setpos;f->get_info=f_getinfo;f->set_info=f_setinfo;f->flush=f_flush;
}
static struct mock_file*handle_alloc(int node){
 for(unsigned i=1;i<MAX_HANDLES;i++)if(!handles[i].used){
  memset(&handles[i],0,sizeof handles[i]);
  handles[i].used=1;handles[i].node=node;init_file_ops(&handles[i].file);
  return &handles[i];
 }
 assert(0);return 0;
}
static status f_open(struct efi_file*f,struct efi_file**out,const uint16_t*name,uint64_t modes,uint64_t attrs){
 (void)f;if(!out||!name)return ERR_STATUS;
 int i=node_index(name);
 if(i>=0&&i==fail_open_node&&fail_open_status)return fail_open_status;
 if(i<0){
  if(!(modes&MODE_CREATE))return EFI_NOT_FOUND;
  for(i=1;i<MAX_NODES;i++)if(!nodes[i].used)break;
  if(i==MAX_NODES)return ERR_STATUS;
  memset(&nodes[i],0,sizeof nodes[i]);nodes[i].used=1;nodes[i].dir=!!(attrs&ATTR_DIRECTORY);
  wide_copy(nodes[i].path,name,wide_len(name)+1);
 }
 struct mock_file*mh=handle_alloc(i);*out=&mh->file;return 0;
}
static status f_close(struct efi_file*f){
 if(f==&root_handle.file)return 0;
 struct mock_file*mh=(struct mock_file*)f;if(!mh->used)return ERR_STATUS;mh->used=0;return 0;
}
static status f_delete(struct efi_file*f){
 if(f==&root_handle.file)return ERR_STATUS;
 struct mock_file*mh=(struct mock_file*)f;if(!mh->used||mh->node<=0||mh->node>=MAX_NODES||!nodes[mh->node].used)return ERR_STATUS;
 if(fail_delete_at>=0&&delete_calls++==fail_delete_at)return ERR_STATUS;
 nodes[mh->node].used=0;mh->used=0;return 0;
}
static status f_read(struct efi_file*f,size_t*size,void*buf){
 struct mock_file*mh=(struct mock_file*)f;if(!size||(!buf&&*size))return ERR_STATUS;
 struct node*n=&nodes[mh->node];if(!n->used||mh->pos>n->len)return ERR_STATUS;
 size_t want=*size;if(want>n->len-mh->pos)want=n->len-mh->pos;
 if(want)memcpy(buf,n->data+mh->pos,want);mh->pos+=want;*size=want;return 0;
}
static status f_write(struct efi_file*f,size_t*size,const void*buf){
 if(fail_writes)return ERR_STATUS;
 struct mock_file*mh=(struct mock_file*)f;if(!size||(!buf&&*size))return ERR_STATUS;
 struct node*n=&nodes[mh->node];if(!n->used||n->dir||mh->pos+*size>MAX_DATA)return ERR_STATUS;
 size_t want=*size;if(want)memcpy(n->data+mh->pos,buf,want);
 mh->pos+=want;if(mh->pos>n->len)n->len=mh->pos;*size=want;return 0;
}
static status f_getpos(struct efi_file*f,uint64_t*p){struct mock_file*mh=(struct mock_file*)f;*p=mh->pos;return 0;}
static status f_setpos(struct efi_file*f,uint64_t p){struct mock_file*mh=(struct mock_file*)f;mh->pos=(size_t)p;return 0;}
static void base_name(const uint16_t path[MAX_PATH],uint16_t out[MAX_PATH]){
 size_t at=0;for(size_t i=0;path[i];i++)if(path[i]=='\\')at=i+1;
 size_t j=0;for(;path[at+j]&&j+1<MAX_PATH;j++)out[j]=path[at+j];out[j]=0;
}
static status f_getinfo(struct efi_file*f,const struct guid*id,size_t*size,void*buf){
 if(!size||!buf||!id)return ERR_STATUS;
 if(f==&root_handle.file){
  if(!guid_equal(id,&fs_info_id))return ERR_STATUS;
  if(*size<sizeof(struct fs_info)){*size=sizeof(struct fs_info);return (1ULL<<63)|5;}
  struct fs_info*info=buf;memset(info,0,sizeof *info);
  info->size=sizeof *info;info->volume_size=64u*1024u*1024u;info->free_space=mock_free_space;info->readonly=mock_fs_readonly;info->block_size=512;
  *size=sizeof *info;return 0;
 }
 if(!guid_equal(id,&file_info_id))return ERR_STATUS;
 struct mock_file*mh=(struct mock_file*)f;struct node*n=&nodes[mh->node];if(!n->used)return ERR_STATUS;
 uint16_t name[MAX_PATH];base_name(n->path,name);
 size_t need=sizeof(struct file_info)+(wide_len(name)+1)*2;
 if(*size<need){*size=need;return (1ULL<<63)|5;}
 memset(buf,0,need);struct file_info*info=buf;
 info->size=need;info->file_size=n->len;info->physical_size=n->len;info->attributes=n->dir?ATTR_DIRECTORY:(ATTR_ARCHIVE|(n->readonly?1u:0u));
 memcpy((unsigned char*)buf+sizeof *info,name,(wide_len(name)+1)*2);
 *size=need;return 0;
}
static status f_setinfo(struct efi_file*f,const struct guid*id,size_t size,void*buf){
 if(fail_writes)return ERR_STATUS;
 if(fail_setinfo_at>=0&&setinfo_calls++==fail_setinfo_at)return ERR_STATUS;
 if(f==&root_handle.file||!id||!buf||!guid_equal(id,&file_info_id)||size<sizeof(struct file_info))return ERR_STATUS;
 struct mock_file*mh=(struct mock_file*)f;struct node*n=&nodes[mh->node];if(!n->used)return ERR_STATUS;
 const uint16_t*name=(const uint16_t*)((const unsigned char*)buf+sizeof(struct file_info));
 size_t max=(size-sizeof(struct file_info))/2;
 size_t nl=0;while(nl<max&&name[nl])nl++;
 if(nl==0||nl==max)return ERR_STATUS;
 size_t slash=0;for(size_t i=0;n->path[i];i++)if(n->path[i]=='\\')slash=i;
 uint16_t fresh[MAX_PATH];size_t p=0;
 for(size_t i=0;i<=slash&&n->path[i];i++)fresh[p++]=n->path[i];
 for(size_t i=0;i<=nl&&p+1<MAX_PATH;i++)fresh[p++]=name[i];
 fresh[p]=0;
 int existing=node_index(fresh);
 if(existing>=0&&existing!=mh->node)return ERR_STATUS;
 wide_copy(n->path,fresh,p+1);return 0;
}
static status f_flush(struct efi_file*f){(void)f;return 0;}
static status root_open(struct efi_fs*fs,struct efi_file**out){(void)fs;if(!out)return ERR_STATUS;*out=&root_handle.file;return 0;}
static status mock_get(handle h,const struct guid*id,void**out){
 if(!id||!out)return ERR_STATUS;
 if(h==(handle)&image&&guid_equal(id,&loaded_id)){*out=&image;return 0;}
 if(h==(handle)&fs_token&&guid_equal(id,&fs_id)){*out=&mock_fs;return 0;}
 return EFI_NOT_FOUND;
}
static status mock_alloc(unsigned type,size_t size,void**out){
 (void)type;if(!out)return ERR_STATUS;void*p=malloc(size);if(!p)return ERR_STATUS;*out=p;return 0;
}
static status mock_memory_map(size_t*len,void*map,size_t*key,size_t*ds,uint32_t*ver){
 if(!len||!map||!key||!ds||!ver)return ERR_STATUS;
 if(*len<40){*len=40;return (1ULL<<63)|5;}
 memset(map,0,40);*key=0;*ds=40;*ver=1;*len=40;return 0;
}
static void mock_free(void*p){free(p);}
struct input_key { uint16_t scan,unicode; };
struct text_in { void*reset; status (*read)(struct text_in*,struct input_key*); handle wait_for_key; };
static struct boot_services mock_boot;
static struct text_out mock_out;
static struct input_key keys[16];
static unsigned key_count,key_index;
static struct text_in mock_in;
static char console_text[16384];
static size_t console_len;
static void reset_console(void){console_len=0;console_text[0]=0;}
static status mock_text_output(struct text_out*o,const uint16_t*t){
 (void)o;
 if(t)for(size_t i=0;t[i]&&console_len+1<sizeof console_text;i++){
  if(t[i]<128)console_text[console_len++]=(char)t[i];
 }
 console_text[console_len]=0;
 return 0;
}
static status mock_read_key(struct text_in*i,struct input_key*out){
 (void)i;if(!out||key_index>=key_count)return ERR_STATUS;*out=keys[key_index++];return 0;
}
static void queue_key(uint16_t scan,uint16_t unicode){assert(key_count<16);keys[key_count++]=(struct input_key){scan,unicode};}
static struct system_table system_table;
static void setup_mock_efi(void){
 memset(nodes,0,sizeof nodes);memset(handles,0,sizeof handles);memset(&root_handle,0,sizeof root_handle);
 reset_console();
 root_handle.used=1;root_handle.node=0;init_file_ops(&root_handle.file);
 mock_fs.revision=0x00010000;mock_fs.root=root_open;
 image.revision=0x00001000;image.parent=0;image.s=0;image.device=&fs_token;
 (void)fs_token;
 memset(&mock_boot,0,sizeof mock_boot);
 mock_boot.fn[4]=(void*)mock_memory_map;
 mock_boot.fn[5]=(void*)mock_alloc;mock_boot.fn[6]=(void*)mock_free;mock_boot.fn[16]=(void*)mock_get;
 mock_out.reset=0;mock_out.output=mock_text_output;
 mock_in.reset=0;mock_in.read=mock_read_key;mock_in.wait_for_key=0;
 memset(&system_table,0,sizeof system_table);system_table.conin=&mock_in;system_table.conout=&mock_out;system_table.boot=&mock_boot;
 key_count=key_index=0;fail_writes=0;fail_setinfo_at=-1;setinfo_calls=0;
 fail_delete_at=-1;delete_calls=0;fail_open_node=-1;fail_open_status=0;
 mock_free_space=64u*1024u*1024u;mock_fs_readonly=0;
 mock_cred_accept=0;preboot_mode=0;preboot_calls=0;
}
static void hex_sha(const unsigned char digest[32],char out[65]){
 static const char h[]="0123456789abcdef";
 for(unsigned i=0;i<32;i++){out[2*i]=h[digest[i]>>4];out[2*i+1]=h[digest[i]&15];}out[64]=0;
}
static void make_payload(unsigned char out[256],unsigned tag){
 memset(out,0,256);out[0]='M';out[1]='Z';out[60]=64;
 out[64]='P';out[65]='E';out[68]=0x64;out[69]=0x86;out[84]=112;
 out[88]=0x0b;out[89]=0x02;out[156]=10;out[200]=(unsigned char)tag;
}
static void der_key(unsigned char out[44],const unsigned char pk[32]){
 memcpy(out,der_prefix,12);memcpy(out+12,pk,32);
}
static void sign_manifest(unsigned char manifest[48],unsigned char sig[64],const unsigned char payload[256],unsigned version,const unsigned char sk[64]){
 memset(manifest,0,48);memcpy(manifest,"VORAUSB1",8);
 manifest[8]=(unsigned char)version;manifest[9]=(unsigned char)(version>>8);
 manifest[12]=(unsigned char)256;manifest[13]=1;
 update_sha256(payload,256,manifest+16);
 crypto_ed25519_sign(sig,sk,manifest,48);
}
static void put_bundle(const char*dir,const unsigned char manifest[48],const unsigned char sig[64],const unsigned char payload[256]){
 char path[160];
 snprintf(path,sizeof path,"%s/manifest.bin",dir);put_file(path,manifest,48);
 snprintf(path,sizeof path,"%s/manifest.sig",dir);put_file(path,sig,64);
 snprintf(path,sizeof path,"%s/BOOTX64.EFI",dir);put_file(path,payload,256);
}
static void put_text_file(const char*path,const char*text){
 put_file(path,(const unsigned char*)text,strlen(text));
}
static void setup_usb(int with_owner){
 setup_mock_efi();
 unsigned char seed[32];memset(seed,1,32);crypto_ed25519_key_pair(key_factory_sk,key_factory_pk,seed);
 memset(seed,2,32);crypto_ed25519_key_pair(key_owner_sk,key_owner_pk,seed);
 memset(seed,3,32);crypto_ed25519_key_pair(key_other_sk,key_other_pk,seed);
 der_key(factory_der,key_factory_pk);der_key(owner_der,key_owner_pk);der_key(other_der,key_other_pk);
 make_payload(factory_payload,10);make_payload(active_payload,11);make_payload(candidate_payload,12);
 unsigned char digest[32];update_sha256(factory_payload,256,digest);hex_sha(digest,factory_sha);
 update_sha256(active_payload,256,digest);hex_sha(digest,active_sha);
 update_sha256(candidate_payload,256,digest);hex_sha(digest,candidate_sha);
 sign_manifest(factory_manifest,factory_sig,factory_payload,10,key_factory_sk);
 sign_manifest(active_manifest,active_sig,active_payload,11,key_owner_sk);
 sign_manifest(candidate_manifest,candidate_sig,candidate_payload,12,key_owner_sk);
 put_file("VORAMNIA/KEY.DER",factory_der,44);
 if(with_owner)put_file("VORAMNIA/OWNER.DER",owner_der,44);
 unsigned char marker[80];
 memcpy(marker,"VORAMNIA-USB-1\n",15);memcpy(marker+15,factory_sha,64);marker[79]='\n';
 memcpy(factory_marker,marker,80);
 put_file("VORAMNIA/FACTORY.TXT",marker,80);
 put_file("EFI/BOOT/BOOTX64.EFI",active_payload,256);
 char dir[160];
 snprintf(dir,sizeof dir,"VORAMNIA/VERSIONS/%s",factory_sha);put_bundle(dir,factory_manifest,factory_sig,factory_payload);
 snprintf(dir,sizeof dir,"VORAMNIA/VERSIONS/%s",active_sha);put_bundle(dir,active_manifest,active_sig,active_payload);
 snprintf(dir,sizeof dir,"VORAMNIA/VERSIONS/%s",candidate_sha);put_bundle(dir,candidate_manifest,candidate_sig,candidate_payload);
 put_file("VORAMNIA/INCOMING/manifest.bin",candidate_manifest,48);
 put_file("VORAMNIA/INCOMING/manifest.sig",candidate_sig,64);
 put_file("VORAMNIA/INCOMING/BOOTX64.EFI",candidate_payload,256);
}

/* Lab 43 host stubs: the fetch action is mocked and counted so the screen test
 * proves that UPDATE.URL never triggers a fetch by itself. */
void draw_wifi_credentials_prompt(const struct boot_info*b,const struct wifi_credentials*c){(void)b;(void)c;}
void draw_persist_update_prompt(const struct boot_info*b){(void)b;}
void wifi_credentials_init(struct wifi_credentials*c){if(c)memset(c,0,sizeof *c);}
enum wifi_cred_result wifi_credentials_unicode(struct wifi_credentials*c,uint16_t u){
 (void)u;if(!mock_cred_accept)return WIFI_CRED_CANCEL;
 if(c)c->field=WIFI_CRED_FIELD_READY;return WIFI_CRED_ACCEPT;
}
void wifi_credentials_destroy(struct wifi_credentials*c){if(c)memset(c,0,sizeof *c);}
int native_preboot_update_run(const struct boot_info*b,const struct wifi_credentials*c,
                              const struct wifi_update_request*r,struct native_init_report*o){
 (void)b;(void)c;if(o)memset(o,0,sizeof *o);preboot_calls++;
 if(!o||!r)return 0;
 if(preboot_mode==2){
  o->result=IWL_BOOT_JOIN_ACTIVE_TIMEOUT;o->update_status=WU_TIMEOUT;o->update_stage=WU_STAGE_HTTP_BODY;
  return 1;
 }
 if(preboot_mode==1&&r->stage){
  struct signed_update_report report={0};
  const int staged=r->stage(r->stage_ctx,candidate_manifest,48,candidate_sig,64,
                           candidate_payload,256,&report);
  if(staged==SU_STAGED){o->update_status=WU_STAGED;o->update_stage=SU_STAGED;}
  else if(staged==SU_IO_ERROR||staged==SU_NO_SPACE){o->update_status=WU_STORE_ERROR;o->update_stage=(uint8_t)staged;}
  else{o->update_status=WU_VERIFY_REFUSED;o->update_stage=(uint8_t)staged;}
  o->result=IWL_BOOT_JOIN_ACTIVE_DONE;
 }
 return 1;
}
int native_init_quarantined(const struct native_init_report*s){
 return s&&(s->result==IWL_BOOT_QUARANTINED||s->emergency!=0);
}
const char* native_init_update_detail(const struct native_init_report*s){
 if(!s)return "NO UPDATE ACTION";
 if(native_init_quarantined(s))return "DMA QUARANTINE - POWER OFF";
 if(s->update_status==WU_STAGED)return "SIGNED PACKAGE STAGED ON USB";
 if(s->update_status==WU_STORE_ERROR&&s->update_stage)
  return signed_update_status_text((enum signed_update_status)s->update_stage);
 if(s->update_status==WU_VERIFY_REFUSED)return signed_update_status_text((enum signed_update_status)s->update_stage);
 if(s->update_status==WU_STORE_ERROR)return "UPDATE STORE FAILED";
 return wifi_update_status_text(s->update_status);
}
void native_init_text(const struct native_init_report*s,char out[INIT_REPORT_LEN]){
 static const char fmt[]="VORA-INIT6 T=43 P=00 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000";
 static const char hx[]="0123456789ABCDEF";
 memcpy(out,fmt,sizeof fmt);
 if(s){
  out[72]=hx[(s->update_status>>4)&15];out[73]=hx[s->update_status&15];
  out[74]=hx[(s->update_stage>>4)&15];out[75]=hx[s->update_stage&15];
 }
}
void draw_native_init(const struct boot_info*b,const struct native_init_report*s){(void)b;(void)s;}

static void assert_factory_intact(void){
 assert(node_bytes("VORAMNIA/FACTORY.TXT",factory_marker,80));
 char path[180];snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",factory_sha);
 assert(node_bytes(path,factory_payload,256));
}
static void assert_no_staged_candidate(void){
 char path[180];snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",candidate_sha);
 assert(node_path_index(path)<0);
}
static void remove_staged_candidate(void){
 static const char*names[]={"BOOTX64.EFI","manifest.bin","manifest.sig"};
 for(unsigned k=0;k<3;k++){
  char path[180];snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/%s",candidate_sha,names[k]);
  int i=node_path_index(path);if(i>0)nodes[i].used=0;
 }
}
static void assert_staged_candidate(void){
 char path[180];
 snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",candidate_sha);
 assert(node_bytes(path,candidate_payload,256));
 snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/manifest.bin",candidate_sha);
 assert(node_bytes(path,candidate_manifest,48));
 snprintf(path,sizeof path,"VORAMNIA/VERSIONS/%s/manifest.sig",candidate_sha);
 assert(node_bytes(path,candidate_sig,64));
}
static void expect_url_refused(void){
 char out[WIFI_UPDATE_URL_MAX];uint8_t status=0xff;out[0]='x';
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==0);
 assert(status==WU_BAD_URL);assert(out[0]==0);
}
static void make_max_url(char out[256]){
 memcpy(out,"http://",7);size_t p=7;
 const size_t labels[]={63,63,63,56};
 for(unsigned l=0;l<sizeof labels/sizeof labels[0];l++){
  if(l)out[p++]='.';
  for(size_t i=0;i<labels[l];i++){out[p]=(char)('a'+(p+i)%26);p++;}
 }
 assert(p==255);out[p]=0;
}
static void test_update_url(void){
 char out[WIFI_UPDATE_URL_MAX];uint8_t status=0xff;
 /* Absent file: compiled fallback is used. */
 setup_usb(1);
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);
 assert(!strcmp(out,"http://192.0.2.10:8080/voramnia/"));

 /* Valid one-line override, with LF and CRLF endings; trailing slash is optional. */
 setup_usb(1);
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.20:9090/voramnia\n");
 status=0xff;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);
 assert(!strcmp(out,"http://192.0.2.20:9090/voramnia"));
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.21:9091/voramnia\r\n");
 status=0xff;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);
 assert(!strcmp(out,"http://192.0.2.21:9091/voramnia"));
 assert(node_bytes("VORAMNIA/UPDATE.URL",(const unsigned char*)"http://192.0.2.21:9091/voramnia\r\n",33));
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.20:1/voramnia/");
 status=0xff;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);assert(!strcmp(out,"http://192.0.2.20:1/voramnia/"));
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.20:65535/voramnia\n");
 status=0xff;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);assert(!strcmp(out,"http://192.0.2.20:65535/voramnia"));

 /* https:// is refused honestly, not treated as malformed and not fetched. */
 put_text_file("VORAMNIA/UPDATE.URL","https://192.0.2.20:9090/voramnia/\n");
 status=0xff;out[0]='x';
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==0);
 assert(status==WU_HTTPS_UNSUPPORTED);
 assert(out[0]==0);

 /* Malformed, multi-line, CR-only, BOM, uppercase, query, port, empty and untrimmed values. */
 const char*bad[]={
  "ftp://192.0.2.20/voramnia/\n","http://\n","http://192.0.2.20/voramnia/?x=1\n",
  "http://192.0.2.20/voramnia?x=1\n","http://192.0.2.20/voramnia/#x\n",
  "http://192.0.2.20/voramnia/ \n","http://192.0.2.20/voramnia/ \r\n",
  "http://192.0.2.20/voramnia/\n\n",
  "http://192.0.2.20/voramnia\nhttp://192.0.2.21/voramnia\n","\n","http://user@192.0.2.20/voramnia/\n",
  " http://192.0.2.20/voramnia/\n","\thttp://192.0.2.20/voramnia/\n",
  "http://192.0.2.20/voramnia/\r",
  "http://192.0.2.20/voramnia/\rhttp://192.0.2.21/voramnia/\n",
  "HTTP://192.0.2.20/voramnia/\n","HTTPS://192.0.2.20/voramnia/\n",
  "http://192.0.2.20:0/voramnia/\n","http://192.0.2.20:65536/voramnia/\n",
  "http://192.0.2.20:70000/voramnia/\n"
 };
 for(size_t i=0;i<sizeof bad/sizeof bad[0];i++){
  setup_usb(1);put_text_file("VORAMNIA/UPDATE.URL",bad[i]);
  expect_url_refused();
 }
 setup_usb(1);
 const unsigned char bom_url[]={0xef,0xbb,0xbf,'h','t','t','p',':','/','/','1','9','2','.','0','.','2','.','2','0','/','\n'};
 put_file("VORAMNIA/UPDATE.URL",bom_url,sizeof bom_url);
 expect_url_refused();
 setup_usb(1);
 const unsigned char nonascii_url[]={ 'h','t','t','p',':','/','/','1','9','2','.','0','.','2','.','2','0','/',0x80,'\n' };
 put_file("VORAMNIA/UPDATE.URL",nonascii_url,sizeof nonascii_url);
 expect_url_refused();
 setup_usb(1);
 const unsigned char utf8_url[]={ 'h','t','t','p',':','/','/','1','9','2','.','0','.','2','.','2','0','/',0xc3,0xa9,'\n' };
 put_file("VORAMNIA/UPDATE.URL",utf8_url,sizeof utf8_url);
 expect_url_refused();
 setup_usb(1);
 put_file("VORAMNIA/UPDATE.URL",(const unsigned char*)"",0);
 expect_url_refused();
 setup_usb(1);
 const unsigned char nul_url[]={ 'h','t','t','p',':','/','/','1','9','2','.','0','.','2','.','2','0','/','\n',0,'x' };
 put_file("VORAMNIA/UPDATE.URL",nul_url,sizeof nul_url);
 expect_url_refused();

 /* Directory, unsupported/open-error file type (e.g. symlink) and unreadable
  * store must set BAD_URL and must not silently use the compiled fallback. */
 setup_usb(1);
 const char*dir_url="http://192.0.2.20/voramnia/";
 put_dir("VORAMNIA/UPDATE.URL",(const unsigned char*)dir_url,strlen(dir_url));
 expect_url_refused();
 setup_usb(1);
 int url_node=put_file("VORAMNIA/UPDATE.URL",(const unsigned char*)dir_url,strlen(dir_url));
 fail_open_node=url_node;fail_open_status=EFI_UNSUPPORTED;
 expect_url_refused();
 setup_usb(1);
 image.device=(handle)0x1234;
 expect_url_refused();

 /* Oversized file (beyond the bounded read) and exact URL/file length limits. */
 setup_usb(1);
 unsigned char big[300];memset(big,'a',sizeof big);
 memcpy(big,"http://",7);big[sizeof big-1]='\n';
 put_file("VORAMNIA/UPDATE.URL",big,sizeof big);
 expect_url_refused();
 setup_usb(1);
 char long_url[256];memcpy(long_url,"http://192.0.2.20/",17);
 for(size_t i=17;i<255;i++)long_url[i]='a';long_url[255]=0;
 put_file("VORAMNIA/UPDATE.URL",(const unsigned char*)long_url,255);
 expect_url_refused();
 setup_usb(1);
 char max_url[256];make_max_url(max_url);
 put_file("VORAMNIA/UPDATE.URL",(const unsigned char*)max_url,255);
 status=0xff;out[0]=0;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);assert(!strcmp(out,max_url));
 unsigned char max_crlf[257];memcpy(max_crlf,max_url,255);max_crlf[255]='\r';max_crlf[256]='\n';
 put_file("VORAMNIA/UPDATE.URL",max_crlf,sizeof max_crlf);
 status=0xff;out[0]=0;
 assert(efi_update_url_load((handle)&image,&system_table,out,sizeof out,&status)==1);
 assert(status==WU_IDLE);assert(!strcmp(out,max_url));
 char too_long[257];memcpy(too_long,max_url,255);too_long[255]='a';too_long[256]=0;
 put_file("VORAMNIA/UPDATE.URL",(const unsigned char*)too_long,256);
 expect_url_refused();
 unsigned char too_long_crlf[258];memcpy(too_long_crlf,too_long,256);too_long_crlf[256]='\r';too_long_crlf[257]='\n';
 put_file("VORAMNIA/UPDATE.URL",too_long_crlf,sizeof too_long_crlf);
 expect_url_refused();
 unsigned char over_cap[259];memcpy(over_cap,max_url,255);over_cap[255]='a';over_cap[256]='b';over_cap[257]='\r';over_cap[258]='\n';
 put_file("VORAMNIA/UPDATE.URL",over_cap,sizeof over_cap);
 expect_url_refused();
}

static void test_update_url_screen(void){
 struct boot_info b;memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 /* A valid override is read at boot but nothing fetches on the W screen. */
 setup_usb(1);
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.55:8080/voramnia\r\n");
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 assert(b.update_url_status==WU_IDLE);
 queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"F: FETCH SIGNED UPDATE OVER WI-FI")!=0);

 /* Absent file uses the compiled fallback, and manual F still waits for credentials. */
 setup_usb(1);
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 assert(b.update_url_status==WU_IDLE);
 assert(!strcmp(b.update_url,"http://192.0.2.10:8080/voramnia/"));
 queue_key(0,'f');queue_key(0x17,0x1b);queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"Wi-Fi update canceled. Nothing fetched.")!=0);

 /* Manual F with a valid override still waits for credentials first. */
 setup_usb(1);
 put_text_file("VORAMNIA/UPDATE.URL","http://192.0.2.55:8080/voramnia\r\n");
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 queue_key(0,'f');queue_key(0x17,0x1b);queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"Wi-Fi update canceled. Nothing fetched.")!=0);

 /* https override is refused on manual F before any card access. */
 setup_usb(1);
 put_text_file("VORAMNIA/UPDATE.URL","https://192.0.2.55:8443/voramnia/\n");
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==0);
 assert(b.update_url_status==WU_HTTPS_UNSUPPORTED);
 queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"VORA-INIT6 T=43")!=0);
 assert(strstr(console_text,"HTTPS NOT AVAILABLE - REFUSED")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert(node_bytes("VORAMNIA/INCOMING/BOOTX64.EFI",candidate_payload,256));

 /* Oversized override is refused on manual F before any card access. */
 setup_usb(1);
 unsigned char huge[300];memset(huge,'b',sizeof huge);
 memcpy(huge,"http://",7);huge[sizeof huge-1]='\n';
 put_file("VORAMNIA/UPDATE.URL",huge,sizeof huge);
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==0);
 assert(b.update_url_status==WU_BAD_URL);
 queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"UPDATE URL INVALID - REFUSED")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));

 /* A directory or unreadable UPDATE.URL is refused on manual F and never falls back. */
 setup_usb(1);
 const char*dir_url="http://192.0.2.55:8080/voramnia/";
 put_dir("VORAMNIA/UPDATE.URL",(const unsigned char*)dir_url,strlen(dir_url));
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==0);
 assert(b.update_url_status==WU_BAD_URL);
 queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"UPDATE URL INVALID - REFUSED")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
}
static void test_update_screen_flow(void){
 static const char url_text[]="http://192.0.2.55:8080/voramnia\r\n";
 struct boot_info b;
 /* Missing FW8265.BIN marker refuses manual F before credentials or fetch. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 memset(&b,0,sizeof b);b.wlan_firmware=0;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"8265 FIRMWARE MISSING OR HASH FAILED ON THIS USB. NOTHING FETCHED.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();assert_no_staged_candidate();scan_no_temps();

 /* A read-only UPDATE.URL is accepted, never modified, and still needs manual F. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 mark_readonly("VORAMNIA/UPDATE.URL");
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 assert(b.update_url_status==WU_IDLE&&!strcmp(b.update_url,"http://192.0.2.55:8080/voramnia"));
 queue_key(0,'f');queue_key(0x17,0x1b);queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==0);
 assert(strstr(console_text,"Wi-Fi update canceled. Nothing fetched.")!=0);
 assert(node_bytes("VORAMNIA/UPDATE.URL",(const unsigned char*)url_text,sizeof url_text-1));
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();assert_no_staged_candidate();scan_no_temps();

 /* Fetch timeout is reported with the exact J code and changes nothing. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 mock_cred_accept=1;preboot_mode=2;
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==1);
 assert(strstr(console_text,"VORA-INIT6 T=43")!=0);
 assert(strstr(console_text,"J=0000080700")!=0);
 assert(strstr(console_text,"UPDATE FETCH TIMED OUT")!=0);
 assert(strstr(console_text,"Nothing changed the active boot file or factory copy.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();assert_no_staged_candidate();scan_no_temps();

 /* Two manual F fetches persist the same staged package, then A+Y applies it. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 mark_readonly("VORAMNIA/UPDATE.URL");
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 mock_cred_accept=1;preboot_mode=1;
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');
 queue_key(0,'a');queue_key(0,'y');preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==1);
 assert(preboot_calls==2);
 assert(strstr(console_text,"SIGNED PACKAGE STAGED ON USB")!=0);
 assert(strstr(console_text,"Signed package staged on this USB. Press A, then Y, to apply. Factory Trial 10 is unchanged.")!=0);
 assert(strstr(console_text,"SIGNED UPDATE APPLIED. POWER OFF TO BOOT IT.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 assert(node_bytes("VORAMNIA/UPDATE.URL",(const unsigned char*)url_text,sizeof url_text-1));
 int staging_node=node_path_index(PERSIST_UPDATE_STAGING_PATH);
 assert(staging_node>0&&nodes[staging_node].len==PERSIST_UPDATE_HEADER_SIZE+256);
 assert(!memcmp(nodes[staging_node].data,PERSIST_UPDATE_MAGIC,8));
 assert(nodes[staging_node].data[12]==0x00&&nodes[staging_node].data[13]==0x01);
 assert(!memcmp(nodes[staging_node].data+PERSIST_UPDATE_HEADER_SIZE,candidate_payload,256));
 assert_factory_intact();assert_staged_candidate();scan_no_temps();

 /* USB full during persistence is refused with SU_NO_SPACE detail and J code. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 mock_cred_accept=1;preboot_mode=1;mock_free_space=100;
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==1);
 assert(strstr(console_text,"J=00000D0B00")!=0);
 assert(strstr(console_text,"NOT ENOUGH FREE SPACE - REFUSED")!=0);
 assert(strstr(console_text,"Nothing changed the active boot file or factory copy.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();assert_no_staged_candidate();scan_no_temps();

 /* Write error during persistence is refused; a later manual fetch recovers. */
 setup_usb(1);remove_staged_candidate();
 put_text_file("VORAMNIA/UPDATE.URL",url_text);
 memset(&b,0,sizeof b);b.wlan_firmware=(const unsigned char*)1;
 assert(efi_update_url_load((handle)&image,&system_table,b.update_url,sizeof b.update_url,&b.update_url_status)==1);
 mock_cred_accept=1;preboot_mode=1;fail_writes=1;
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');queue_key(0x17,0x1b);preboot_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(preboot_calls==1);
 assert(strstr(console_text,"J=00000D0100")!=0);
 assert(strstr(console_text,"STORAGE READ OR WRITE FAILED")!=0);
 assert(strstr(console_text,"Nothing changed the active boot file or factory copy.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();assert_no_staged_candidate();scan_no_temps();
 fail_writes=0;key_count=key_index=0;reset_console();
 queue_key(0,'f');queue_key(0,'c');queue_key(0,'f');queue_key(0,'a');queue_key(0,'y');
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==1);
 assert(strstr(console_text,"SIGNED UPDATE APPLIED. POWER OFF TO BOOT IT.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 assert_factory_intact();assert_staged_candidate();scan_no_temps();

 /* Corrupted or partial staged files are refused before activation. */
 setup_usb(1);
 char staged_path[180];
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",candidate_sha);
 int boot_node=node_path_index(staged_path);assert(boot_node>0);nodes[boot_node].data[10]^=1;
 queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(strstr(console_text,"WRONG PACKAGE HASH - REFUSED")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();scan_no_temps();
 setup_usb(1);queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/manifest.bin",candidate_sha);
 int manifest_node=node_path_index(staged_path);assert(manifest_node>0);nodes[manifest_node].used=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(strstr(console_text,"NO VERIFIED STAGED PACKAGE - STAGE FIRST")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 assert_factory_intact();scan_no_temps();

 /* A failed backup cleanup after committed activation still reports success. */
 setup_usb(1);
 queue_key(0,'a');queue_key(0,'y');
 fail_delete_at=0;delete_calls=0;
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==1);
 assert(strstr(console_text,"SIGNED UPDATE APPLIED. POWER OFF TO BOOT IT.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 assert_factory_intact();scan_no_temps();

 /* A torn active boot file is restored by explicit R+Y, and a repeated A
  * on the next screen is refused without changing the candidate. */
 setup_usb(1);
 int active_node=node_path_index("EFI/BOOT/BOOTX64.EFI");assert(active_node>0);nodes[active_node].len=64;
 queue_key(0,'r');queue_key(0,'y');
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==1);
 assert(strstr(console_text,"FACTORY TRIAL 10 RESTORED. POWER OFF TO BOOT IT.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",factory_payload,256));
 assert_factory_intact();scan_no_temps();
 setup_usb(1);queue_key(0,'a');queue_key(0,'y');
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==1);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 reset_console();key_count=key_index=0;
 queue_key(0,'a');queue_key(0x17,0x1b);
 assert(efi_network_update_screen((handle)&image,&system_table,&b)==0);
 assert(strstr(console_text,"No verified staged package. Press F first.")!=0);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 assert_factory_intact();scan_no_temps();
}

int main(void){
 /* Snapshot with both owner and factory keys must serve each key at its own
  * path, so the native RAM stager can verify the factory copy and active
  * owner-signed build. */
 setup_usb(1);
 struct update_snapshot snap;
 assert(efi_update_snapshot((handle)&image,&system_table,&snap)==1);
 assert(snap.valid&&snap.has_owner);
 assert(!memcmp(snap.trusted_key_der,owner_der,44));
 assert(!memcmp(snap.factory_key_der,factory_der,44));
 struct signed_update_report report;
 int staged=native_update_stage_cb(&snap,candidate_manifest,48,candidate_sig,64,candidate_payload,256,&report);
 assert(staged==SU_STAGED);
 assert(report.version==12&&report.active_version==11&&report.factory_version==10);

 /* A present but invalid OWNER.DER must invalidate the snapshot, not fall
  * back to the factory key like an absent owner key. */
 int owner=node_path_index("VORAMNIA/OWNER.DER");assert(owner>=0);
 nodes[owner].len=0;assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 nodes[owner].len=45;memset(nodes[owner].data,0,45);assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 memcpy(nodes[owner].data,owner_der,44);nodes[owner].len=44;
 memset(nodes[owner].data,0x11,44);assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 memcpy(nodes[owner].data,owner_der,44);
 assert(efi_update_snapshot((handle)&image,&system_table,&snap)==1);

 /* An invalid PIN key in the active version directory is also refused. */
 char pin_path[160];snprintf(pin_path,sizeof pin_path,"VORAMNIA/VERSIONS/%s/PIN.DER",active_sha);
 unsigned char bad_pin[44]={0};put_file(pin_path,bad_pin,44);
 assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 nodes[node_path_index(pin_path)].used=0;
 assert(efi_update_snapshot((handle)&image,&system_table,&snap)==1);

 /* Absent OWNER.DER uses the factory key for both paths. */
 setup_usb(0);
 assert(efi_update_snapshot((handle)&image,&system_table,&snap)==1);
 assert(snap.valid&&!snap.has_owner);
 assert(!memcmp(snap.trusted_key_der,factory_der,44));
 assert(!memcmp(snap.factory_key_der,factory_der,44));

 /* Invalid factory key and malformed marker are refused by the snapshot. */
 setup_usb(1);
 int fk=node_path_index("VORAMNIA/KEY.DER");assert(fk>=0);
 unsigned char saved_key[44];memcpy(saved_key,nodes[fk].data,44);
 nodes[fk].data[0]^=1;assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 memcpy(nodes[fk].data,saved_key,44);
 int marker=node_path_index("VORAMNIA/FACTORY.TXT");assert(marker>=0);
 nodes[marker].data[0]='X';assert(efi_update_snapshot((handle)&image,&system_table,&snap)==0);
 nodes[marker].data[0]='V';assert(efi_update_snapshot((handle)&image,&system_table,&snap)==1);

 /* A failed write during apply must not delete or corrupt the active boot
  * file. The UEFI store writes a verified temporary file before replacing. */
 setup_usb(1);
 queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 fail_writes=1;
 efi_signed_update_screen((handle)&image,&system_table);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 scan_no_temps();

 /* A normal apply swaps in the candidate and leaves no temporary files. */
 setup_usb(1);
 queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 fail_writes=0;
 efi_signed_update_screen((handle)&image,&system_table);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",candidate_payload,256));
 scan_no_temps();

 /* A failed first rename (active -> backup) leaves the active file intact. */
 setup_usb(1);
 queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 fail_setinfo_at=0;
 efi_signed_update_screen((handle)&image,&system_table);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 scan_no_temps();

 /* A failed second rename (temp -> active) restores the backup. */
 setup_usb(1);
 queue_key(0,'a');queue_key(0,'y');queue_key(0x17,0x1b);
 fail_setinfo_at=1;
 efi_signed_update_screen((handle)&image,&system_table);
 assert(node_bytes("EFI/BOOT/BOOTX64.EFI",active_payload,256));
 scan_no_temps();

 test_update_url();
 test_update_url_screen();
 test_update_screen_flow();
 puts("PASS: UEFI snapshot trust keys, UPDATE.URL override/fallback/refusals/read-only, manual-only fetch persistence, repeated fetch/apply, missing firmware, timeout/full/write-error refusals, corrupted/partial staged files, cleanup-failure commit, tear recovery, and clean temp swap");
 return 0;
}
