#include "persist_update.h"
#include "update_manifest.h"

#define PERSIST_UPDATE_PATH_CAP 256u
#ifdef VORAMNIA_TEST_REPORT_LIMITS
static size_t test_boot_report_entry_max=0;
void persist_update_test_set_report_entry_max(size_t max){test_boot_report_entry_max=max;}
static size_t boot_report_entry_max_override(void){return test_boot_report_entry_max;}
#else
static size_t boot_report_entry_max_override(void){return 0u;}
#endif

static uint32_t le32(const unsigned char*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void put_le32(unsigned char*p,uint32_t v){
 p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);
 p[2]=(unsigned char)(v>>16);p[3]=(unsigned char)(v>>24);
}
static int equal(const unsigned char*a,const unsigned char*b,size_t n){
 for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;
 return 1;
}
static void move_up(unsigned char*d,const unsigned char*s,size_t n){
 for(size_t i=n;i>0;i--)d[i-1]=s[i-1];
}
static int temp_path(const char*path,char*out,size_t cap){
 if(!path||!*path||!out||!cap)return 0;
 size_t n=0;
 while(path[n]){
  if(n+1>=cap)return 0;
  out[n]=path[n];n++;
 }
 for(size_t i=0;PERSIST_UPDATE_TEMP_SUFFIX[i];i++){
  if(n+1>=cap)return 0;
  out[n++]=PERSIST_UPDATE_TEMP_SUFFIX[i];
 }
 out[n]=0;
 return 1;
}
static void set_failure_path(char*out,size_t cap,const char*path){
 if(!out||!cap)return;
 size_t i=0;
 while(path&&path[i]&&i+1u<cap){out[i]=path[i];i++;}
 out[i]=0;
}
static int staging_read_only(const struct signed_update_io*io){
 if(!io||!io->store_state)return 0;
 return io->store_state(io->ctx,PERSIST_UPDATE_STAGING_DIR)==2;
}
static enum persist_update_status io_failure_status(const struct signed_update_io*io,const char*path){
 int reason=io&&io->io_failure_reason?io->io_failure_reason(io->ctx,path):0;
 if(reason==1)return PU_NO_SPACE;
 if(reason==2)return PU_STAGING_READ_ONLY;
 return PU_SHORT_WRITE;
}
static int free_space_known(const struct signed_update_io*io,uint64_t*out){
 uint64_t free=0;
 if(!io||!io->free_bytes||!io->free_bytes(io->ctx,&free))return 0;
 if(out)*out=free;
 return 1;
}
static int marker_matches(const struct signed_update_io*io,const unsigned char target_hash[32],
 unsigned char*workspace,size_t cap){
 if(!io->read_file||cap<PERSIST_UPDATE_MARKER_SIZE)return 0;
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_MARKER_PATH,workspace,cap,&got);
 if(r!=1||got!=PERSIST_UPDATE_MARKER_SIZE)return 0;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MARKER_MAGIC[i])return 0;
 if(le32(workspace+8)!=PERSIST_UPDATE_MARKER_VERSION)return 0;
 return equal(workspace+12,target_hash,32);
}
static enum persist_update_status write_marker(const struct signed_update_io*io,
 const unsigned char target_hash[32],unsigned char*workspace,size_t cap){
 if(!io->write_file||!io->read_file||!workspace||cap<PERSIST_UPDATE_MARKER_SIZE)
  return PU_IO_ERROR;
 for(size_t i=0;i<8;i++)workspace[i]=(unsigned char)PERSIST_UPDATE_MARKER_MAGIC[i];
 put_le32(workspace+8,PERSIST_UPDATE_MARKER_VERSION);
 for(size_t i=0;i<32;i++)workspace[12+i]=target_hash[i];
 if(!io->write_file(io->ctx,PERSIST_UPDATE_MARKER_PATH,workspace,PERSIST_UPDATE_MARKER_SIZE))
  return io_failure_status(io,PERSIST_UPDATE_MARKER_PATH);
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_MARKER_PATH,workspace,cap,&got);
 if(r==-2)return PU_READBACK_MISMATCH;
 if(r==0)return PU_READBACK_MISMATCH;
 if(r<0)return PU_IO_ERROR;
 if(got!=PERSIST_UPDATE_MARKER_SIZE)return PU_READBACK_MISMATCH;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MARKER_MAGIC[i])
  return PU_READBACK_MISMATCH;
 if(le32(workspace+8)!=PERSIST_UPDATE_MARKER_VERSION)return PU_READBACK_MISMATCH;
 if(!equal(workspace+12,target_hash,32))return PU_READBACK_MISMATCH;
 return PU_OK;
}

enum persist_update_status persist_update_write(const struct signed_update_io*io,const char*staging_path,
 const unsigned char*payload,size_t len,unsigned char*workspace,size_t cap){
 if(!io||!io->write_file||!io->read_file||!staging_path||!*staging_path||!workspace)
  return PU_IO_ERROR;
 if(!payload&&len)return PU_IO_ERROR;
 if(!len)return PU_BAD_HEADER;
 if(len>SIGNED_UPDATE_PAYLOAD_LIMIT)return PU_TOO_LARGE;
 if(cap<PERSIST_UPDATE_HEADER_SIZE||cap-PERSIST_UPDATE_HEADER_SIZE<len)return PU_IO_ERROR;
 const size_t total=PERSIST_UPDATE_HEADER_SIZE+len;
 unsigned char expected[32];
 update_sha256(payload,len,expected);
 for(size_t i=0;i<8;i++)workspace[i]=(unsigned char)PERSIST_UPDATE_MAGIC[i];
 put_le32(workspace+8,PERSIST_UPDATE_VERSION);
 put_le32(workspace+12,(uint32_t)len);
 for(size_t i=0;i<32;i++)workspace[16+i]=expected[i];
 for(size_t i=0;i<len;i++)workspace[PERSIST_UPDATE_HEADER_SIZE+i]=payload[i];
 if(!io->write_file(io->ctx,staging_path,workspace,total))
  return io_failure_status(io,staging_path);
 size_t got=0;
 int r=io->read_file(io->ctx,staging_path,workspace,cap,&got);
 if(r==-2)return PU_READBACK_MISMATCH;
 if(r==0)return PU_READBACK_MISMATCH;
 if(r<0)return PU_IO_ERROR;
 if(got!=total)return PU_READBACK_MISMATCH;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MAGIC[i])
  return PU_READBACK_MISMATCH;
 if(le32(workspace+8)!=PERSIST_UPDATE_VERSION||le32(workspace+12)!=len)
  return PU_READBACK_MISMATCH;
 unsigned char stored[32],actual[32];
 for(size_t i=0;i<32;i++)stored[i]=workspace[16+i];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,len,actual);
 if(!equal(actual,stored,32)||!equal(stored,expected,32))return PU_BAD_CHECKSUM;
 if(!equal(workspace+PERSIST_UPDATE_HEADER_SIZE,payload,len))return PU_READBACK_MISMATCH;
 return PU_OK;
}

enum persist_update_status persist_update_verify(const struct signed_update_io*io,const char*staging_path,
 unsigned char*workspace,size_t cap,size_t*payload_len){
 if(payload_len)*payload_len=0;
 if(!io||!io->read_file||!staging_path||!*staging_path||!workspace)return PU_IO_ERROR;
 size_t got=0;
 int r=io->read_file(io->ctx,staging_path,workspace,cap,&got);
 if(r==0)return PU_NOT_STAGED;
 if(r==-2)return PU_TOO_LARGE;
 if(r<0)return PU_IO_ERROR;
 if(got<PERSIST_UPDATE_HEADER_SIZE)return PU_TRUNCATED;
 for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MAGIC[i])
  return PU_BAD_HEADER;
 uint32_t version=le32(workspace+8);
 if(version!=PERSIST_UPDATE_VERSION&&version!=PERSIST_UPDATE_LEGACY_VERSION)return PU_BAD_HEADER;
 uint32_t len=le32(workspace+12);
 if(!len)return PU_BAD_HEADER;
 if(len>SIGNED_UPDATE_PAYLOAD_LIMIT)return PU_TOO_LARGE;
 size_t total=PERSIST_UPDATE_HEADER_SIZE+(size_t)len;
 if(got<total)return PU_TRUNCATED;
 if(got>total)return PU_READBACK_MISMATCH;
 unsigned char digest[32];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,len,digest);
 if(!equal(digest,workspace+16,32))return PU_BAD_CHECKSUM;
 if(payload_len)*payload_len=(size_t)len;
 return PU_OK;
}

enum persist_update_status persist_update_apply(const struct signed_update_io*io,const char*staging_path,
 const char*target_path,unsigned char*workspace,size_t cap,size_t*applied_len){
 if(applied_len)*applied_len=0;
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !staging_path||!*staging_path||!target_path||!*target_path||!workspace)return PU_IO_ERROR;
 if(staging_read_only(io))return PU_STAGING_READ_ONLY;
 char temp[PERSIST_UPDATE_PATH_CAP];
 if(!temp_path(target_path,temp,sizeof temp))return PU_IO_ERROR;
 (void)io->delete_file(io->ctx,temp);
 /* Back up the current valid target with its own length and SHA-256 header
  * before doing anything that can touch the target or temp path. */
 size_t got=0;
 int r=io->read_file(io->ctx,target_path,workspace,cap,&got);
 if(r==-2)return PU_TOO_LARGE;
 if(r<0)return PU_IO_ERROR;
 if(r==1){
  size_t old_len=0;
  enum persist_update_status st=PU_OK;
  if(got>=8&&equal(workspace,(const unsigned char*)PERSIST_UPDATE_MAGIC,8)){
   st=persist_update_verify(io,target_path,workspace,cap,&old_len);
   if(st!=PU_OK)return st;
   /* persist_update_verify leaves the old payload at workspace + header. */
  }else{
   /* Accept a raw legacy target as the old payload and wrap it in a record. */
   if(!got)return PU_BAD_HEADER;
   if(got>SIGNED_UPDATE_PAYLOAD_LIMIT)return PU_TOO_LARGE;
   old_len=got;
   move_up(workspace+PERSIST_UPDATE_HEADER_SIZE,workspace,old_len);
  }
  uint64_t free=0;
  if(free_space_known(io,&free)&&
     free<(uint64_t)PERSIST_UPDATE_HEADER_SIZE+(uint64_t)old_len)
   return PU_NO_SPACE;
  st=persist_update_write(io,PERSIST_UPDATE_PREV_PATH,workspace+PERSIST_UPDATE_HEADER_SIZE,
                          old_len,workspace,cap);
  if(st!=PU_OK)return st;
 }
 /* Verify the staged record only after the backup is written and verified.
  * A bad payload checksum refuses here and leaves the old target and backup. */
 size_t new_len=0;
 enum persist_update_status st=persist_update_verify(io,staging_path,workspace,cap,&new_len);
 if(st!=PU_OK)return st;
 unsigned char new_hash[32];
 for(size_t i=0;i<32;i++)new_hash[i]=workspace[16+i];
 uint64_t free=0;
 if(free_space_known(io,&free)){
  uint64_t temp_total=(uint64_t)PERSIST_UPDATE_HEADER_SIZE+(uint64_t)new_len;
  if(free<temp_total)return PU_NO_SPACE;
  if(free-temp_total<PERSIST_UPDATE_MARKER_SIZE)return PU_NO_SPACE;
 }
 /* Write the new target record to the temp path and verify the write before
  * renaming it over the target. */
 st=persist_update_write(io,temp,workspace+PERSIST_UPDATE_HEADER_SIZE,new_len,workspace,cap);
 if(st!=PU_OK){(void)io->delete_file(io->ctx,temp);return st;}
 if(!io->rename_file(io->ctx,temp,target_path)){
  (void)io->delete_file(io->ctx,temp);
  return io_failure_status(io,target_path);
 }
 size_t got_len=0;
 st=persist_update_verify(io,target_path,workspace,cap,&got_len);
 if(st!=PU_OK)return st;
 if(got_len!=new_len)return PU_READBACK_MISMATCH;
 unsigned char actual[32];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,got_len,actual);
 if(!equal(actual,new_hash,32))return PU_READBACK_MISMATCH;
 st=write_marker(io,actual,workspace,cap);
 if(st!=PU_OK)return st;
 if(applied_len)*applied_len=new_len;
 return PU_APPLIED;
}

static enum persist_update_status restore_target_record(const struct signed_update_io*io,
 const char*target_path,char*temp,unsigned char*workspace,size_t cap,
 size_t prev_len,const unsigned char prev_hash[32],char*fail_path,size_t fail_cap){
 if(staging_read_only(io))return PU_STAGING_READ_ONLY;
 uint64_t free=0;
 if(free_space_known(io,&free)){
  uint64_t temp_total=(uint64_t)PERSIST_UPDATE_HEADER_SIZE+(uint64_t)prev_len;
  if(free<temp_total){
   set_failure_path(fail_path,fail_cap,temp);
   return PU_NO_SPACE;
  }
  if(free-temp_total<PERSIST_UPDATE_MARKER_SIZE){
   set_failure_path(fail_path,fail_cap,PERSIST_UPDATE_MARKER_PATH);
   return PU_NO_SPACE;
  }
 }
 enum persist_update_status st=persist_update_write(io,temp,
  workspace+PERSIST_UPDATE_HEADER_SIZE,prev_len,workspace,cap);
 if(st!=PU_OK){
  if(st==PU_NO_SPACE||st==PU_STAGING_READ_ONLY)set_failure_path(fail_path,fail_cap,temp);
  (void)io->delete_file(io->ctx,temp);return st;
 }
 if(!io->rename_file(io->ctx,temp,target_path)){
  enum persist_update_status rf=io_failure_status(io,target_path);
  if(rf==PU_NO_SPACE||rf==PU_STAGING_READ_ONLY)set_failure_path(fail_path,fail_cap,target_path);
  (void)io->delete_file(io->ctx,temp);
  return rf;
 }
 size_t got_len=0;
 st=persist_update_verify(io,target_path,workspace,cap,&got_len);
 if(st!=PU_OK)return st;
 if(got_len!=prev_len)return PU_READBACK_MISMATCH;
 unsigned char actual[32];
 update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,got_len,actual);
 if(!equal(actual,prev_hash,32))return PU_READBACK_MISMATCH;
 return PU_OK;
}

static int boot_slot_decode(const unsigned char*slot,struct persist_update_boot_entry*out){
 if(!slot||!out)return 0;
 for(size_t i=0;i<8;i++)if(slot[i]!=(unsigned char)PERSIST_UPDATE_BOOT_LOG_MAGIC[i])return 0;
 if(le32(slot+8)!=PERSIST_UPDATE_BOOT_LOG_VERSION)return 0;
 uint32_t seq=le32(slot+12);
 uint32_t code=le32(slot+16);
 if(!seq||code>(uint32_t)PU_STAGING_READ_ONLY)return 0;
 uint32_t h=2166136261u;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++){
  unsigned char b=(i>=28u&&i<32u)?0:slot[i];
  h^=b;h*=16777619u;
 }
 if(h!=le32(slot+28))return 0;
 out->sequence=seq;out->boot_step=le32(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET);
 out->code=(enum persist_update_status)code;
 for(size_t i=0;i<8;i++)out->payload_hash[i]=slot[20+i];
 out->detail[0]=0;
 for(size_t i=0;i+1<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP;i++){
  unsigned char c=slot[PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET+i];
  if(!c)break;
  if(c<32||c>126)break;
  out->detail[i]=(char)c;out->detail[i+1]=0;
 }
 return 1;
}
enum boot_slot_kind {
 BOOT_SLOT_EMPTY=0,
 BOOT_SLOT_VALID,
 BOOT_SLOT_FUTURE,
 BOOT_SLOT_BAD_MAGIC,
 BOOT_SLOT_INVALID
};
static enum boot_slot_kind boot_slot_classify(const unsigned char*slot,
 struct persist_update_boot_entry*out){
 int all_zero=1;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++)
  if(slot[i]){all_zero=0;break;}
 if(all_zero)return BOOT_SLOT_EMPTY;
 int magic_ok=1;
 for(size_t i=0;i<8;i++)
  if(slot[i]!=(unsigned char)PERSIST_UPDATE_BOOT_LOG_MAGIC[i]){magic_ok=0;break;}
 if(!magic_ok)return BOOT_SLOT_BAD_MAGIC;
 uint32_t version=le32(slot+8);
 if(version>PERSIST_UPDATE_BOOT_LOG_VERSION)return BOOT_SLOT_FUTURE;
 if(version!=PERSIST_UPDATE_BOOT_LOG_VERSION)return BOOT_SLOT_INVALID;
 return boot_slot_decode(slot,out)?BOOT_SLOT_VALID:BOOT_SLOT_INVALID;
}
struct boot_log_meta {
 unsigned char bad_magic_mask;
 unsigned char future_mask;
 uint32_t repeat_seq[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 unsigned char repeat_count;
 unsigned char unreadable;
};
static void boot_log_meta_scan(const struct signed_update_io*io,unsigned char*workspace,size_t cap,
 struct boot_log_meta*out){
 if(!out)return;
 unsigned char*p=(unsigned char*)out;
 for(size_t i=0;i<sizeof *out;i++)p[i]=0;
 if(!io||!io->read_file||!workspace||cap<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)return;
 size_t read_cap=cap<PERSIST_UPDATE_BOOT_LOG_CAP?cap:PERSIST_UPDATE_BOOT_LOG_CAP;
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_PATH,workspace,read_cap,&got);
 if(r!=1||got>read_cap)return;
 size_t present=got/PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 if(present>PERSIST_UPDATE_BOOT_LOG_SLOTS)present=PERSIST_UPDATE_BOOT_LOG_SLOTS;
 uint32_t unique_seq[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t unique_count=0,valid_count=0,empty_count=0;
 for(size_t i=0;i<present;i++){
  struct persist_update_boot_entry e;
  enum boot_slot_kind kind=boot_slot_classify(workspace+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,&e);
  if(kind==BOOT_SLOT_BAD_MAGIC)out->bad_magic_mask|=(unsigned char)(1u<<i);
  else if(kind==BOOT_SLOT_FUTURE)out->future_mask|=(unsigned char)(1u<<i);
  else if(kind==BOOT_SLOT_EMPTY)empty_count++;
  else if(kind==BOOT_SLOT_VALID){
   valid_count++;
   int seen=0;
   for(size_t j=0;j<unique_count;j++)if(unique_seq[j]==e.sequence){seen=1;break;}
   if(seen){
    int already=0;
    for(size_t j=0;j<out->repeat_count;j++)
     if(out->repeat_seq[j]==e.sequence){already=1;break;}
    if(!already&&out->repeat_count<PERSIST_UPDATE_BOOT_LOG_SLOTS)
     out->repeat_seq[out->repeat_count++]=e.sequence;
   }else if(unique_count<PERSIST_UPDATE_BOOT_LOG_SLOTS){
    unique_seq[unique_count++]=e.sequence;
   }
  }
 }
 for(size_t i=1;i<out->repeat_count;i++){
  uint32_t key=out->repeat_seq[i];
  size_t j=i;
  while(j>0&&out->repeat_seq[j-1]>key){out->repeat_seq[j]=out->repeat_seq[j-1];j--;}
  out->repeat_seq[j]=key;
 }
 if(present==PERSIST_UPDATE_BOOT_LOG_SLOTS&&valid_count==0&&empty_count==0)
  out->unreadable=1;
}
static void boot_slot_zero(unsigned char*p,size_t n){
 for(size_t i=0;i<n;i++)p[i]=0;
}
static int path_join_name(const char*dir,const char*name,char*out,size_t cap){
 if(!dir||!name||!out||!cap)return 0;
 size_t n=0;
 for(size_t i=0;dir[i];i++){if(n+1>=cap)return 0;out[n++]=dir[i];}
 if(!n||out[n-1]!='/'){if(n+1>=cap)return 0;out[n++]='/';}
 for(size_t i=0;name[i];i++){if(n+1>=cap)return 0;out[n++]=name[i];}
 out[n]=0;return 1;
}
static int text_is(const char*a,const char*b){
 if(!a||!b)return 0;
 while(*a&&*a==*b){a++;b++;}
 return *a==*b;
}
static int name_ends_with(const char*name,const char*suffix){
 size_t n=0,sn=0;
 while(name&&name[n])n++;
 while(suffix&&suffix[sn])sn++;
 if(!name||!suffix||sn>n)return 0;
 for(size_t i=0;i<sn;i++)if(name[n-sn+i]!=suffix[i])return 0;
 return 1;
}
static int name_is_report_old(const char*name){
 if(!name)return 0;
 static const char base[]="BOOT.RPT.OLD";
 if(text_is(name,base))return 1;
 size_t i=0;
 while(base[i]){if(name[i]!=base[i])return 0;i++;}
 if(name[i]!='.')return 0;
 i++;
 if(!name[i])return 0;
 for(;name[i];i++)if(name[i]<'0'||name[i]>'9')return 0;
 return 1;
}
#define SELFCHECK_MAX_NAMES 16u
#define SELFCHECK_NAME_CAP 64u
struct selfcheck_names {
 char names[SELFCHECK_MAX_NAMES][SELFCHECK_NAME_CAP];
 unsigned count;
 int overflow;
};
static void selfcheck_collect(void*ctx,const char*name){
 struct selfcheck_names*c=ctx;
 if(!c||!name||!*name)return;
 if(text_is(name,".")||text_is(name,".."))return;
 size_t n=0;
 while(name[n]){
  if(n+1>=SELFCHECK_NAME_CAP){c->overflow=1;return;}
  n++;
 }
 if(c->count>=SELFCHECK_MAX_NAMES){c->overflow=1;return;}
 for(size_t i=0;i<=n;i++)c->names[c->count][i]=name[i];
 c->count++;
}
static int selfcheck_has_name(const struct selfcheck_names*c,const char*name){
 if(!c||!name)return 0;
 for(unsigned i=0;i<c->count;i++)if(text_is(c->names[i],name))return 1;
 return 0;
}
static void selfcheck_names_add(struct selfcheck_names*c,const char*name){
 if(!c||!name||!*name||selfcheck_has_name(c,name))return;
 if(c->count>=SELFCHECK_MAX_NAMES){c->overflow=1;return;}
 size_t n=0;
 while(name[n]&&n+1<SELFCHECK_NAME_CAP)n++;
 for(size_t i=0;i<=n;i++)c->names[c->count][i]=name[i];
 c->count++;
}
static int boot_log_is_selfcheck(enum persist_update_status code){
 return code>=PU_SC_CLEAN&&code<=PU_SC_SCAN_FAILED;
}
static uint32_t boot_log_next_step(const struct signed_update_io*io,unsigned char*workspace,size_t cap){
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=persist_update_boot_log_read(io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,workspace,cap);
 uint32_t completed=0,max_step=0;
 for(size_t i=0;i<count;i++){
  if(entries[i].boot_step>max_step)max_step=entries[i].boot_step;
  if(!boot_log_is_selfcheck(entries[i].code))completed++;
 }
 uint32_t next=completed+1u;
 if(max_step>=next)next=max_step+1u;
 if(!next)next=1u;
 return next;
}
static uint32_t boot_log_append_detail(const struct signed_update_io*io,enum persist_update_status status,
 const unsigned char hash8[8],const char*detail,unsigned char*workspace,size_t cap,uint32_t boot_step,
 int *wrapped){
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !workspace||cap<PERSIST_UPDATE_BOOT_LOG_CAP)return 0;
 (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_PATH,workspace,
                     PERSIST_UPDATE_BOOT_LOG_CAP,&got);
 if(r<0&&r!=-2)return 0;
 if(r==1&&got<=PERSIST_UPDATE_BOOT_LOG_CAP){
  for(size_t i=got;i<PERSIST_UPDATE_BOOT_LOG_CAP;i++)workspace[i]=0;
 }else{
  got=0;
  boot_slot_zero(workspace,PERSIST_UPDATE_BOOT_LOG_CAP);
 }
 uint32_t max_seq=0,oldest_seq=0;
 size_t oldest_idx=PERSIST_UPDATE_BOOT_LOG_SLOTS;
 size_t present=got/PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 if(present>PERSIST_UPDATE_BOOT_LOG_SLOTS)present=PERSIST_UPDATE_BOOT_LOG_SLOTS;
 if((got%PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)!=0&&present<PERSIST_UPDATE_BOOT_LOG_SLOTS)
  boot_slot_zero(workspace+present*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                 PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 unsigned char state[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS;i++){
  state[i]=0;
  if(i>=present)continue;
  struct persist_update_boot_entry e;
  enum boot_slot_kind kind=boot_slot_classify(workspace+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,&e);
  if(kind==BOOT_SLOT_VALID){
   state[i]=1;
   if(e.sequence>max_seq)max_seq=e.sequence;
   if(oldest_idx==PERSIST_UPDATE_BOOT_LOG_SLOTS||e.sequence<oldest_seq){
    oldest_seq=e.sequence;oldest_idx=i;
   }
  }else if(kind!=BOOT_SLOT_EMPTY){
   state[i]=2;
  }
 }
 uint32_t next=max_seq+1u;
 if(!next)next=1u;
 size_t pref=(size_t)((next-1u)%PERSIST_UPDATE_BOOT_LOG_SLOTS);
 size_t idx=PERSIST_UPDATE_BOOT_LOG_SLOTS;
 if(state[pref]==0||state[pref]==1){
  idx=pref;
 }else{
  for(size_t k=1;k<PERSIST_UPDATE_BOOT_LOG_SLOTS;k++){
   size_t candidate=(pref+k)%PERSIST_UPDATE_BOOT_LOG_SLOTS;
   if(state[candidate]==0){idx=candidate;break;}
  }
  if(idx==PERSIST_UPDATE_BOOT_LOG_SLOTS&&oldest_idx<PERSIST_UPDATE_BOOT_LOG_SLOTS)
   idx=oldest_idx;
 }
 /* Never overwrite a future-version or other untrusted slot. If every slot
  * is untrusted, leave the log byte-for-byte unchanged. */
 if(idx==PERSIST_UPDATE_BOOT_LOG_SLOTS)return next;
 if(wrapped&&state[idx]==1)*wrapped=1;
 unsigned char*slot=workspace+idx*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 boot_slot_zero(slot,PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 for(size_t i=0;i<8;i++)slot[i]=(unsigned char)PERSIST_UPDATE_BOOT_LOG_MAGIC[i];
 put_le32(slot+8,PERSIST_UPDATE_BOOT_LOG_VERSION);
 put_le32(slot+12,next);
 put_le32(slot+16,(uint32_t)status);
 for(size_t i=0;i<8;i++)slot[20+i]=hash8?hash8[i]:0;
 put_le32(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET,boot_step?boot_step:1u);
 if(detail&&*detail){
  size_t n=0;
  while(detail[n]&&n+1<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP)n++;
  for(size_t i=0;i<n;i++)slot[PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET+i]=(unsigned char)detail[i];
 }
 uint32_t h=2166136261u;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++){
  unsigned char b=(i>=28u&&i<32u)?0:slot[i];
  h^=b;h*=16777619u;
 }
 put_le32(slot+28,h);
 if(!io->write_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH,workspace,
                    PERSIST_UPDATE_BOOT_LOG_CAP)){
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
  return next;
 }
 if(!io->rename_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH,PERSIST_UPDATE_BOOT_LOG_PATH)){
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 }
 return next;
}
static uint32_t boot_log_append(const struct signed_update_io*io,enum persist_update_status status,
 const unsigned char hash8[8],unsigned char*workspace,size_t cap,uint32_t boot_step,int *wrapped){
 return boot_log_append_detail(io,status,hash8,0,workspace,cap,boot_step,wrapped);
}
static void boot_log_append_unexpected(const struct signed_update_io*io,const char*name,
 const unsigned char hash8[8],unsigned char*workspace,size_t cap,uint32_t boot_step,int *wrapped){
 char detail[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
 size_t pos=0;
 static const char prefix[]="unexpected=";
 for(size_t i=0;prefix[i]&&pos+1<sizeof detail;i++)detail[pos++]=prefix[i];
 for(size_t i=0;name&&name[i]&&pos+1<sizeof detail;i++){
  unsigned char c=(unsigned char)name[i];
  detail[pos++]=(c>=32u&&c<=126u)?(char)c:'?';
 }
 detail[pos]=0;
 boot_log_append_detail(io,PU_SC_UNEXPECTED_FILE,hash8,detail,workspace,cap,boot_step,wrapped);
}

static void set_mismatch_detail(char*out,size_t cap,const char*text){
 if(!out||!cap)return;
 size_t i=0;
 while(text&&text[i]&&i+1<cap){out[i]=text[i];i++;}
 out[i]=0;
}
static int consistency_record_header(const unsigned char*buf,size_t got,
 uint32_t*version,uint32_t*length){
 if(!buf||got<PERSIST_UPDATE_HEADER_SIZE)return 0;
 for(size_t i=0;i<8;i++)if(buf[i]!=(unsigned char)PERSIST_UPDATE_MAGIC[i])return 0;
 uint32_t ver=le32(buf+8);
 if(ver!=PERSIST_UPDATE_VERSION&&ver!=PERSIST_UPDATE_LEGACY_VERSION)return 0;
 uint32_t len=le32(buf+12);
 if(!len||len>SIGNED_UPDATE_PAYLOAD_LIMIT)return 0;
 if(got!=PERSIST_UPDATE_HEADER_SIZE+(size_t)len)return 0;
 if(version)*version=ver;
 if(length)*length=len;
 return 1;
}
static enum persist_update_status check_staging_consistency(const struct signed_update_io*io,
 const char*target_path,unsigned char*workspace,size_t cap,char*detail,size_t detail_cap){
 if(detail&&detail_cap)detail[0]=0;
 if(!io||!io->read_file||!target_path||!*target_path||!workspace)return PU_OK;
 unsigned char target_hash[32]={0};
 int target_ok=0,target_missing=0,target_bad=0;
 uint32_t target_version=0;
 size_t target_len=0;
 enum persist_update_status ts=persist_update_verify(io,target_path,workspace,cap,&target_len);
 if(ts==PU_OK){
  target_ok=1;
  for(size_t i=0;i<32;i++)target_hash[i]=workspace[16+i];
  target_version=le32(workspace+8);
 }else if(ts==PU_NOT_STAGED){
  target_missing=1;
 }else{
  target_bad=1;
 }
 /* Check 1: APPLIED.MKR payload SHA against actual target hash. */
 int marker_present=0,marker_valid=0;
 unsigned char marker_hash[32];
 size_t mgot=0;
 int mr=io->read_file(io->ctx,PERSIST_UPDATE_MARKER_PATH,workspace,cap,&mgot);
 if(mr!=0){
  marker_present=1;
  if(mr==1&&mgot==PERSIST_UPDATE_MARKER_SIZE){
   int magic_ok=1;
   for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_MARKER_MAGIC[i])magic_ok=0;
   if(magic_ok&&le32(workspace+8)==PERSIST_UPDATE_MARKER_VERSION){
    marker_valid=1;
    for(size_t i=0;i<32;i++)marker_hash[i]=workspace[12+i];
   }
  }
 }
 if(marker_valid){
  if(target_missing){
   set_mismatch_detail(detail,detail_cap,"mismatch=APPLIED.MKR stale (target missing)");
   return PU_STATE_MISMATCH;
  }
  if(target_bad){
   set_mismatch_detail(detail,detail_cap,"mismatch=APPLIED.MKR stale (target invalid)");
   return PU_STATE_MISMATCH;
  }
  if(target_ok&&!equal(marker_hash,target_hash,32)){
   set_mismatch_detail(detail,detail_cap,"mismatch=APPLIED.MKR stale (target hash differs)");
   return PU_STATE_MISMATCH;
  }
 }
 /* Check 2: BOOTX64.EFI.PST payload SHA against actual staged payload hash. */
 size_t pgot=0;
 int pr=io->read_file(io->ctx,PERSIST_UPDATE_STAGING_PATH,workspace,cap,&pgot);
 if(pr==1){
  uint32_t pver=0,plen=0;
  if(consistency_record_header(workspace,pgot,&pver,&plen)){
   unsigned char actual[32];
   update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,plen,actual);
   if(!equal(actual,workspace+16,32)){
    set_mismatch_detail(detail,detail_cap,"mismatch=BOOTX64.EFI.PST stale (payload hash differs)");
    return PU_STATE_MISMATCH;
   }
  }
 }
 /* Check 3: ROLLBACK.REQ payload SHA against the target hash it names.
  * Missing, malformed, current-target, and stale requests stay rollback
  * refusal codes, not a state mismatch. */
 size_t rgot=0;
 int rr=io->read_file(io->ctx,PERSIST_UPDATE_ROLLBACK_PATH,workspace,cap,&rgot);
 if(rr==1&&rgot==PERSIST_UPDATE_ROLLBACK_HEADER_SIZE){
  int magic_ok=1;
  for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_ROLLBACK_MAGIC[i])magic_ok=0;
  if(magic_ok&&le32(workspace+8)==PERSIST_UPDATE_ROLLBACK_VERSION&&
     le32(workspace+12)==PERSIST_UPDATE_VERSION){
   unsigned char request_hash[32];
   for(size_t i=0;i<32;i++)request_hash[i]=workspace[16+i];
   size_t vgot=0;
   int vr=io->read_file(io->ctx,PERSIST_UPDATE_PREV_PATH,workspace,cap,&vgot);
   if(vr==1){
    uint32_t vver=0,vlen=0;
    if(consistency_record_header(workspace,vgot,&vver,&vlen)){
     unsigned char actual[32];
     update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,vlen,actual);
     if(equal(workspace+16,request_hash,32)&&!equal(actual,request_hash,32)){
      set_mismatch_detail(detail,detail_cap,"mismatch=PREV.BIN stale (payload hash differs)");
      return PU_STATE_MISMATCH;
     }
    }
   }
  }
 }
 /* Check 4: target record/ledger version against marker presence. */
 if(target_ok&&target_version==PERSIST_UPDATE_LEGACY_VERSION&&marker_present){
  set_mismatch_detail(detail,detail_cap,"mismatch=APPLIED.MKR stale (target version 1)");
  return PU_STATE_MISMATCH;
 }
 return PU_OK;
}

static enum persist_update_status boot_internal(const struct signed_update_io*io,const char*target_path,
 unsigned char*workspace,size_t cap,size_t*payload_len,int*refused_request,
 char*mismatch,size_t mismatch_cap,char*no_space,size_t no_space_cap){
 if(payload_len)*payload_len=0;
 if(refused_request)*refused_request=0;
 if(mismatch&&mismatch_cap)mismatch[0]=0;
 if(no_space&&no_space_cap)no_space[0]=0;
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !target_path||!*target_path||!workspace)return PU_IO_ERROR;
 enum persist_update_status consistency=check_staging_consistency(io,target_path,workspace,cap,
  mismatch,mismatch_cap);
 if(consistency!=PU_OK)return consistency;
 char temp[PERSIST_UPDATE_PATH_CAP];
 if(!temp_path(target_path,temp,sizeof temp))return PU_IO_ERROR;
 (void)io->delete_file(io->ctx,temp);
 int have_request=0;
 unsigned char request_hash[32];
 size_t req_got=0;
 int req_r=io->read_file(io->ctx,PERSIST_UPDATE_ROLLBACK_PATH,workspace,cap,&req_got);
 if(req_r!=0){
  if(req_r==-2){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BAD_REQUEST;
  }
  if(req_r<0)return PU_IO_ERROR;
  have_request=1;
  if(req_got!=PERSIST_UPDATE_ROLLBACK_HEADER_SIZE){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BAD_REQUEST;
  }
  for(size_t i=0;i<8;i++)if(workspace[i]!=(unsigned char)PERSIST_UPDATE_ROLLBACK_MAGIC[i]){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BAD_REQUEST;
  }
  uint32_t req_ver=le32(workspace+8);
  uint32_t named_ver=le32(workspace+12);
  if(req_ver<named_ver){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_OLD_FORMAT;
  }
  if(req_ver!=PERSIST_UPDATE_ROLLBACK_VERSION||named_ver!=PERSIST_UPDATE_VERSION){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BAD_REQUEST;
  }
  for(size_t i=0;i<32;i++)request_hash[i]=workspace[16+i];
 }
 if(have_request){
  unsigned char current_hash[32];
  int current_valid=0;
  size_t current_len=0;
  enum persist_update_status cur_st=persist_update_verify(io,target_path,workspace,cap,&current_len);
  if(cur_st==PU_OK){
   for(size_t i=0;i<32;i++)current_hash[i]=workspace[16+i];
   current_valid=1;
  }
  size_t prev_len=0;
  enum persist_update_status bst=persist_update_verify(io,PERSIST_UPDATE_PREV_PATH,
   workspace,cap,&prev_len);
  if(bst==PU_NOT_STAGED){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_NO_BACKUP;
  }
  if(bst!=PU_OK){
   if(bst==PU_IO_ERROR)return PU_IO_ERROR;
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BACKUP_MISMATCH;
  }
  unsigned char prev_hash[32];
  for(size_t i=0;i<32;i++)prev_hash[i]=workspace[16+i];
  if(current_valid&&equal(current_hash,request_hash,32)){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_CURRENT;
  }
  if(!equal(prev_hash,request_hash,32)){
   if(refused_request)*refused_request=1;
   return PU_ROLLBACK_BACKUP_MISMATCH;
  }
  enum persist_update_status st=restore_target_record(io,target_path,temp,workspace,cap,
   prev_len,prev_hash,no_space,no_space_cap);
  if(st!=PU_OK)return st;
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_ROLLBACK_PATH);
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_MARKER_PATH);
  st=write_marker(io,prev_hash,workspace,cap);
  if(st!=PU_OK){
   if(st==PU_NO_SPACE||st==PU_STAGING_READ_ONLY)
    set_failure_path(no_space,no_space_cap,PERSIST_UPDATE_MARKER_PATH);
   return st;
  }
  if(payload_len)*payload_len=prev_len;
  return PU_ROLLED_BACK;
 }
 size_t len=0;
 enum persist_update_status st=persist_update_verify(io,target_path,workspace,cap,&len);
 if(st==PU_OK){
  uint32_t version=le32(workspace+8);
  unsigned char target_hash[32];
  for(size_t i=0;i<32;i++)target_hash[i]=workspace[16+i];
  if(version==PERSIST_UPDATE_LEGACY_VERSION){
   /* Legacy version 1 records predate the marker and count as finished. */
   (void)io->delete_file(io->ctx,PERSIST_UPDATE_MARKER_PATH);
   if(payload_len)*payload_len=len;
   return PU_OK;
  }
  if(marker_matches(io,target_hash,workspace,cap)){
   /* Finished version 2 target: self-check drops an unneeded backup. */
   if(payload_len)*payload_len=len;
   return PU_OK;
  }
  /* Version 2 target with no matching marker: apply did not finish. */
 }
 (void)io->delete_file(io->ctx,PERSIST_UPDATE_MARKER_PATH);
 size_t prev_len=0;
 enum persist_update_status bst=persist_update_verify(io,PERSIST_UPDATE_PREV_PATH,workspace,cap,&prev_len);
 if(bst!=PU_OK)return PU_NO_BACKUP;
 unsigned char prev_hash[32];
 for(size_t i=0;i<32;i++)prev_hash[i]=workspace[16+i];
 st=restore_target_record(io,target_path,temp,workspace,cap,prev_len,prev_hash,
  no_space,no_space_cap);
 if(st!=PU_OK)return st;
 st=write_marker(io,prev_hash,workspace,cap);
 if(st!=PU_OK){
  if(st==PU_NO_SPACE||st==PU_STAGING_READ_ONLY)
   set_failure_path(no_space,no_space_cap,PERSIST_UPDATE_MARKER_PATH);
  return st;
 }
 if(payload_len)*payload_len=prev_len;
 return PU_RESTORED_PREV;
}

static enum persist_update_status selfcheck_run(const struct signed_update_io*io,const char*target_path,
 unsigned char*workspace,size_t cap,int prev_used,int refused_request,uint32_t boot_step,
 int preserve_prev,int *log_wrapped,struct selfcheck_names *unexpected_out){
 if(unexpected_out){unexpected_out->count=0;unexpected_out->overflow=0;}
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !target_path||!*target_path||!workspace||cap<PERSIST_UPDATE_HEADER_SIZE)
  return PU_SC_SCAN_FAILED;
 unsigned char hash8[8]={0};
 int target_valid=0,marker_ok=0,target_complete=0;
 size_t tlen=0;
 if(persist_update_verify(io,target_path,workspace,cap,&tlen)==PU_OK){
  target_valid=1;
  unsigned char target_hash[32];
  for(size_t i=0;i<32;i++)target_hash[i]=workspace[16+i];
  for(size_t i=0;i<8;i++)hash8[i]=target_hash[i];
  uint32_t ver=le32(workspace+8);
  marker_ok=marker_matches(io,target_hash,workspace,cap);
  if(ver==PERSIST_UPDATE_LEGACY_VERSION||marker_ok)target_complete=1;
 }
 if(!io->list_dir){
  boot_log_append(io,PU_SC_SCAN_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
  return PU_SC_SCAN_FAILED;
 }
 struct selfcheck_names names;
 names.count=0;names.overflow=0;
 if(!io->list_dir(io->ctx,PERSIST_UPDATE_STAGING_DIR,selfcheck_collect,&names)){
  boot_log_append(io,PU_SC_SCAN_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
  return PU_SC_SCAN_FAILED;
 }
 enum persist_update_status last=PU_SC_CLEAN;
 int delete_failed=0;
 int unexpected=names.overflow?1:0;
 if(names.overflow){
  boot_log_append(io,PU_SC_UNEXPECTED_FILE,hash8,workspace,cap,boot_step,log_wrapped);
  if(unexpected_out)unexpected_out->overflow=1;
 }
 /* Step 1: leftover .TMP files. */
 if(!delete_failed){
  for(unsigned i=0;i<names.count;i++){
   if(!name_ends_with(names.names[i],".TMP"))continue;
   char full[PERSIST_UPDATE_PATH_CAP];
   if(!path_join_name(PERSIST_UPDATE_STAGING_DIR,names.names[i],full,sizeof full)||
      !io->delete_file(io->ctx,full)){
    boot_log_append(io,PU_SC_DELETE_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
    delete_failed=1;break;
   }
   boot_log_append(io,PU_SC_REMOVED_TMP,hash8,workspace,cap,boot_step,log_wrapped);
   last=PU_SC_REMOVED_TMP;
  }
 }
 /* Step 2: refused request file. */
 if(!delete_failed&&selfcheck_has_name(&names,"ROLLBACK.REQ")){
  if(!refused_request){
   boot_log_append_unexpected(io,"ROLLBACK.REQ",hash8,workspace,cap,boot_step,log_wrapped);
   if(unexpected_out)selfcheck_names_add(unexpected_out,"ROLLBACK.REQ");
   unexpected=1;
  }else if(io->delete_file(io->ctx,PERSIST_UPDATE_ROLLBACK_PATH)){
   boot_log_append(io,PU_SC_REMOVED_REQUEST,hash8,workspace,cap,boot_step,log_wrapped);
   last=PU_SC_REMOVED_REQUEST;
  }else{
   boot_log_append(io,PU_SC_DELETE_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
   delete_failed=1;
  }
 }
 /* Step 3: orphaned .PST staging record when target and marker match. */
 if(!delete_failed&&selfcheck_has_name(&names,"BOOTX64.EFI.PST")){
  size_t slen=0;
  enum persist_update_status pst=persist_update_verify(io,PERSIST_UPDATE_STAGING_PATH,workspace,cap,&slen);
  if(pst!=PU_OK){
   boot_log_append_unexpected(io,"BOOTX64.EFI.PST",hash8,workspace,cap,boot_step,log_wrapped);
   if(unexpected_out)selfcheck_names_add(unexpected_out,"BOOTX64.EFI.PST");
   unexpected=1;
  }else if(target_valid&&marker_ok){
   if(io->delete_file(io->ctx,PERSIST_UPDATE_STAGING_PATH)){
    boot_log_append(io,PU_SC_REMOVED_ORPHAN_PST,hash8,workspace,cap,boot_step,log_wrapped);
    last=PU_SC_REMOVED_ORPHAN_PST;
   }else{
    boot_log_append(io,PU_SC_DELETE_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
    delete_failed=1;
   }
  }
 }
 /* Step 4: PREV.BIN only when target is current and complete. */
 if(!delete_failed&&selfcheck_has_name(&names,"PREV.BIN")){
  if(!target_complete){
   boot_log_append(io,PU_SC_KEPT_PREV_UNVERIFIED,hash8,workspace,cap,boot_step,log_wrapped);
   last=PU_SC_KEPT_PREV_UNVERIFIED;
  }else if(prev_used||refused_request){
   boot_log_append(io,PU_SC_KEPT_PREV_IN_USE,hash8,workspace,cap,boot_step,log_wrapped);
   last=PU_SC_KEPT_PREV_IN_USE;
  }else if(preserve_prev){
   /* Report upgrade boot leaves every existing staging record unchanged. */
  }else if(io->delete_file(io->ctx,PERSIST_UPDATE_PREV_PATH)){
   boot_log_append(io,PU_SC_REMOVED_PREV,hash8,workspace,cap,boot_step,log_wrapped);
   last=PU_SC_REMOVED_PREV;
  }else{
   boot_log_append(io,PU_SC_DELETE_FAILED,hash8,workspace,cap,boot_step,log_wrapped);
   delete_failed=1;
  }
 }
 /* Leave unexpected files alone and report each. */
 for(unsigned i=0;i<names.count;i++){
  const char*n=names.names[i];
  if(name_ends_with(n,".TMP"))continue;
  if(text_is(n,"BOOT.LOG")||text_is(n,"BOOT.RPT")||name_is_report_old(n)||
     text_is(n,"APPLIED.MKR")||text_is(n,"PREV.BIN")||text_is(n,"ROLLBACK.REQ")||
     text_is(n,"BOOTX64.EFI.PST"))continue;
  boot_log_append_unexpected(io,n,hash8,workspace,cap,boot_step,log_wrapped);
  if(unexpected_out)selfcheck_names_add(unexpected_out,n);
  unexpected=1;
 }
 if(delete_failed)return PU_SC_DELETE_FAILED;
 if(unexpected)return PU_SC_UNEXPECTED_FILE;
 return last;
}

enum boot_report_old_kind {
 BOOT_REPORT_OLD_NONE=0,
 BOOT_REPORT_OLD_FORMAT2,
 BOOT_REPORT_OLD_LEGACY,
 BOOT_REPORT_OLD_UNKNOWN
};
struct boot_report_old {
 enum boot_report_old_kind kind;
 struct persist_update_boot_entry history[PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY];
 size_t history_count;
 int truncated;
 char notice[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
};
#define PERSIST_UPDATE_BOOT_REPORT_UPGRADE_HISTORY (PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY+1u)
#define PERSIST_UPDATE_BOOT_REPORT_READ_CAP 2048u
#define PERSIST_UPDATE_BOOT_REPORT_UPGRADE_NOTICE "report=format 1 truncated; kept readable history"
static int report_line_is(const char*line,size_t len,const char*lit){
 size_t i=0;
 while(i<len&&lit[i]&&line[i]==lit[i])i++;
 return i==len&&!lit[i];
}
static int report_parse_dec(const char*s,size_t len,uint32_t*out){
 if(!len)return 0;
 uint32_t v=0;
 for(size_t i=0;i<len;i++){
  if(s[i]<'0'||s[i]>'9')return 0;
  uint32_t d=(uint32_t)(s[i]-'0');
  if(v>(UINT32_MAX-d)/10u)return 0;
  v=v*10u+d;
 }
 *out=v;
 return 1;
}
static int report_status_from_name(const char*s,size_t len,enum persist_update_status*out){
 for(int i=(int)PU_OK;i<=(int)PU_STAGING_READ_ONLY;i++){
  const char*name=persist_update_status_code_name((enum persist_update_status)i);
  size_t n=0;
  while(name&&name[n])n++;
  if(n!=len)continue;
  size_t j=0;
  while(j<len&&name[j]==s[j])j++;
  if(j==len){*out=(enum persist_update_status)i;return 1;}
 }
 return 0;
}
static void report_notice_piece(char*out,size_t cap,size_t*pos,const char*s,size_t len){
 if(!out||!cap||!pos)return;
 for(size_t i=0;i<len&&*pos+1u<cap;i++)out[(*pos)++]=s[i];
 out[*pos]=0;
}
static void parse_boot_report_legacy(const unsigned char*buf,size_t got,size_t pos,
 struct boot_report_old*out){
 int bad=0,saw_history=0,saw_end=0;
 uint32_t expected=0;
 size_t count=0;
 while(pos<got){
  size_t nl=pos;
  while(nl<got&&buf[nl]!='\n')nl++;
  if(nl>=got){bad=1;break;}
  const char*line=(const char*)buf+pos;
  size_t len=nl-pos;
  pos=nl+1u;
  if(report_line_is(line,len,"end")){
   saw_end=1;
   if(pos!=got)bad=1;
   break;
  }
  if(len>=8u&&equal((const unsigned char*)line,(const unsigned char*)"history=",8)){
   if(saw_history){bad=1;break;}
   uint32_t declared=0;
   if(!report_parse_dec(line+8u,len-8u,&declared)||declared>PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY){
    bad=1;break;
   }
   saw_history=1;
   expected=declared;
   continue;
  }
  if(len>=5u&&equal((const unsigned char*)line,(const unsigned char*)"boot=",5)){
   size_t idx=5u;
   while(idx<len&&line[idx]>='0'&&line[idx]<='9')idx++;
   if(idx>5u&&idx+8u<=len&&line[idx]==' '&&
      equal((const unsigned char*)line+idx+1u,(const unsigned char*)"status=",7)){
    uint32_t seq=0;
    enum persist_update_status code=PU_OK;
    if(!report_parse_dec(line+5u,idx-5u,&seq)||!seq||
       !report_status_from_name(line+idx+8u,len-(idx+8u),&code)||
       count>=PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY){bad=1;break;}
    out->history[count].sequence=seq;
    out->history[count].boot_step=0;
    out->history[count].code=code;
    for(size_t j=0;j<8u;j++)out->history[count].payload_hash[j]=0;
    for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP;j++)out->history[count].detail[j]=0;
    count++;
    continue;
   }
   /* A headline boot= line has no status= suffix; parse already complete. */
   uint32_t ignored=0;
   if(idx==len&&report_parse_dec(line+5u,len-5u,&ignored))continue;
   bad=1;break;
  }
  if((len>=7u&&equal((const unsigned char*)line,(const unsigned char*)"status=",7))||
     (len>=10u&&equal((const unsigned char*)line,(const unsigned char*)"selfcheck=",10))||
     (len>=9u&&equal((const unsigned char*)line,(const unsigned char*)"mismatch=",9))||
     (len>=9u&&equal((const unsigned char*)line,(const unsigned char*)"no-space=",9)))continue;
  bad=1;
  break;
 }
 out->history_count=count;
 if(!saw_history||!saw_end||bad||expected!=(uint32_t)count)out->truncated=1;
 if(out->truncated){
  size_t p=0;
  report_notice_piece(out->notice,sizeof out->notice,&p,
   PERSIST_UPDATE_BOOT_REPORT_UPGRADE_NOTICE,sizeof PERSIST_UPDATE_BOOT_REPORT_UPGRADE_NOTICE-1u);
 }
}
static void inspect_boot_report(const struct signed_update_io*io,unsigned char*workspace,size_t cap,
 struct boot_report_old*out){
 for(size_t i=0;i<sizeof *out;i++)((unsigned char*)out)[i]=0;
 if(!io||!io->read_file||!workspace||cap<64u)return;
 size_t read_cap=cap<PERSIST_UPDATE_BOOT_REPORT_READ_CAP?cap:PERSIST_UPDATE_BOOT_REPORT_READ_CAP;
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_PATH,workspace,read_cap,&got);
 if(r!=1)return;
 static const char header[]="VORAMNIA BOOT REPORT\n";
 size_t header_len=sizeof header-1u;
 if(got<header_len||!equal(workspace,(const unsigned char*)header,header_len))return;
 size_t pos=header_len;
 size_t nl=pos;
 while(nl<got&&workspace[nl]!='\n')nl++;
 if(nl>=got)return;
 static const char fprefix[]="format=";
 size_t fprefix_len=sizeof fprefix-1u;
 if(nl-pos<fprefix_len||!equal(workspace+pos,(const unsigned char*)fprefix,fprefix_len))return;
 const unsigned char*value=workspace+pos+fprefix_len;
 size_t vlen=nl-(pos+fprefix_len);
 if(vlen==1u&&value[0]=='2'){
  out->kind=BOOT_REPORT_OLD_FORMAT2;
  return;
 }
 if(vlen==1u&&value[0]=='1'){
  out->kind=BOOT_REPORT_OLD_LEGACY;
  parse_boot_report_legacy(workspace,got,nl+1u,out);
  return;
 }
 out->kind=BOOT_REPORT_OLD_UNKNOWN;
 size_t p=0;
 static const char uprefix[]="report=unknown format ";
 static const char usuffix[]="; preserved as BOOT.RPT.OLD";
 report_notice_piece(out->notice,sizeof out->notice,&p,uprefix,sizeof uprefix-1u);
 for(size_t i=0;i<vlen&&i<24u;i++){
  unsigned char c=value[i];
  if(c<33u||c>126u)c='?';
  report_notice_piece(out->notice,sizeof out->notice,&p,(const char*)&c,1u);
 }
 report_notice_piece(out->notice,sizeof out->notice,&p,usuffix,sizeof usuffix-1u);
}
static void log_detail_cat(char*out,size_t cap,const char*s){
 if(!out||!cap||!s||!*s)return;
 size_t n=0;
 while(n+1u<cap&&out[n])n++;
 if(n&&n+1u<cap)out[n++]=';';
 if(n&&n+1u<cap)out[n++]=' ';
 size_t i=0;
 while(s[i]&&n+1u<cap)out[n++]=s[i++];
 out[n]=0;
}

static void boot_log_note_report_failure(const struct signed_update_io*io,uint32_t sequence,
 unsigned char*workspace,size_t cap){
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !workspace||cap<PERSIST_UPDATE_BOOT_LOG_CAP+PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP)return;
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_PATH,workspace,
                     PERSIST_UPDATE_BOOT_LOG_CAP,&got);
 if(r!=1||got!=PERSIST_UPDATE_BOOT_LOG_CAP)return;
 const char*note="report=BOOT.RPT write failed";
 size_t note_len=0;while(note[note_len])note_len++;
 int found=0;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS;i++){
  unsigned char*slot=workspace+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
  struct persist_update_boot_entry e;
  if(!boot_slot_decode(slot,&e)||e.sequence!=sequence)continue;
  char*detail=(char*)workspace+PERSIST_UPDATE_BOOT_LOG_CAP;
  size_t existing=0;
  while(existing+1u<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP&&e.detail[existing]){
   detail[existing]=e.detail[existing];existing++;
  }
  size_t room=PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP-1u-note_len;
  if(existing&&room>=2u){
   room-=2u;
   if(existing>room)existing=room;
  }else if(existing){
   existing=0;
  }
  size_t p=0;
  for(size_t j=0;j<existing;j++)detail[p++]=e.detail[j];
  if(existing){detail[p++]=';';detail[p++]=' ';}
  for(size_t j=0;j<note_len&&p+1u<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP;j++)detail[p++]=note[j];
  detail[p]=0;
  for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP;j++)slot[PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET+j]=0;
  for(size_t j=0;j<p;j++)slot[PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET+j]=(unsigned char)detail[j];
  uint32_t h=2166136261u;
  for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;j++){
   unsigned char b=(j>=28u&&j<32u)?0:slot[j];
   h^=b;h*=16777619u;
  }
  put_le32(slot+28,h);
  found=1;
  break;
 }
 if(!found)return;
 (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 if(!io->write_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH,workspace,
                    PERSIST_UPDATE_BOOT_LOG_CAP)){
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
  return;
 }
 if(!io->rename_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH,PERSIST_UPDATE_BOOT_LOG_PATH))
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
}

static int write_boot_report_file(const struct signed_update_io*io,uint32_t boot_step,uint32_t boot_sequence,
 enum persist_update_status status,enum persist_update_status selfcheck,
 const char*mismatch,const char*no_space,const char*unexpected,int log_wrapped,
 const struct boot_log_meta*log_meta,const struct boot_report_old*old_report,
 unsigned char*workspace,size_t cap);

enum persist_update_status persist_update_boot_report(const struct signed_update_io*io,const char*target_path,
 unsigned char*workspace,size_t cap,size_t*payload_len,enum persist_update_status*selfcheck_code){
 if(selfcheck_code)*selfcheck_code=PU_SC_CLEAN;
 if(payload_len)*payload_len=0;
 if(!io||!io->read_file||!io->write_file||!io->rename_file||!io->delete_file||
    !target_path||!*target_path||!workspace)return PU_IO_ERROR;
 if(staging_read_only(io)){
  if(payload_len&&cap>=PERSIST_UPDATE_HEADER_SIZE){
   size_t got=0;
   if(persist_update_verify(io,target_path,workspace,cap,&got)==PU_OK)*payload_len=got;
  }
  if(selfcheck_code)*selfcheck_code=PU_STAGING_READ_ONLY;
  return PU_STAGING_READ_ONLY;
 }
 struct boot_log_meta log_meta;
 boot_log_meta_scan(io,workspace,cap,&log_meta);
 struct boot_report_old old_report;
 inspect_boot_report(io,workspace,cap,&old_report);
 int refused_request=0;
 uint32_t boot_step=boot_log_next_step(io,workspace,cap);
 size_t len=0;
 char detail_buf[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
 detail_buf[0]=0;
 enum persist_update_status st=boot_internal(io,target_path,workspace,cap,&len,&refused_request,
  detail_buf,sizeof detail_buf,detail_buf,sizeof detail_buf);
 if(payload_len)*payload_len=len;
 if(st==PU_STAGING_READ_ONLY){
  if(payload_len&&cap>=PERSIST_UPDATE_HEADER_SIZE){
   size_t got=0;
   if(persist_update_verify(io,target_path,workspace,cap,&got)==PU_OK)*payload_len=got;
  }
  if(selfcheck_code)*selfcheck_code=PU_STAGING_READ_ONLY;
  return st;
 }
 unsigned char hash8[8]={0};
 if(cap>=PERSIST_UPDATE_HEADER_SIZE){
  size_t got=0;
  if(persist_update_verify(io,target_path,workspace,cap,&got)==PU_OK)
   for(size_t i=0;i<8;i++)hash8[i]=workspace[16+i];
 }
 enum persist_update_status sc;
 int log_wrapped=0;
 struct selfcheck_names unexpected_names;
 unexpected_names.count=0;unexpected_names.overflow=0;
 if(st==PU_STATE_MISMATCH){
  /* A mismatch skips the self-check so no staging file is removed. */
  sc=PU_STATE_MISMATCH;
 }else{
  int prev_used=(st==PU_RESTORED_PREV||st==PU_ROLLED_BACK);
  int preserve_prev=(old_report.kind==BOOT_REPORT_OLD_LEGACY||
                     old_report.kind==BOOT_REPORT_OLD_UNKNOWN);
  sc=selfcheck_run(io,target_path,workspace,cap,prev_used,refused_request,boot_step,
                   preserve_prev,&log_wrapped,&unexpected_names);
 }
 if(selfcheck_code)*selfcheck_code=sc;
 const char*detail=(st==PU_STATE_MISMATCH)?detail_buf:0;
 const char*no_space=(st==PU_NO_SPACE&&detail_buf[0])?detail_buf:0;
 const char*unexpected=unexpected_names.count?unexpected_names.names[0]:0;
 char log_detail[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
 log_detail[0]=0;
 if(detail)log_detail_cat(log_detail,sizeof log_detail,detail);
 if(old_report.notice[0])log_detail_cat(log_detail,sizeof log_detail,old_report.notice);
 uint32_t boot_sequence=boot_log_append_detail(io,st,hash8,log_detail[0]?log_detail:0,
  workspace,cap,boot_step,&log_wrapped);
 if(!write_boot_report_file(io,boot_step,boot_sequence,st,sc,detail,no_space,unexpected,log_wrapped,
                            &log_meta,&old_report,workspace,cap))
  boot_log_note_report_failure(io,boot_sequence,workspace,cap);
 return st;
}

enum persist_update_status persist_update_boot(const struct signed_update_io*io,const char*target_path,
 unsigned char*workspace,size_t cap,size_t*payload_len){
 return persist_update_boot_report(io,target_path,workspace,cap,payload_len,0);
}

enum persist_update_status persist_update_staging_selfcheck(const struct signed_update_io*io,const char*target_path,
 unsigned char*workspace,size_t cap){
 if(staging_read_only(io))return PU_STAGING_READ_ONLY;
 char mismatch[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
 enum persist_update_status st=check_staging_consistency(io,target_path,workspace,cap,
  mismatch,sizeof mismatch);
 if(st!=PU_OK)return st;
 uint32_t boot_step=boot_log_next_step(io,workspace,cap);
 return selfcheck_run(io,target_path,workspace,cap,0,0,boot_step,0,0,0);
}

size_t persist_update_boot_log_read(const struct signed_update_io*io,struct persist_update_boot_entry*out,
 size_t max_entries,unsigned char*workspace,size_t cap){
 if(!io||!io->read_file||!out||!max_entries||!workspace||cap<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)return 0;
 size_t read_cap=cap<PERSIST_UPDATE_BOOT_LOG_CAP?cap:PERSIST_UPDATE_BOOT_LOG_CAP;
 size_t got=0;
 int r=io->read_file(io->ctx,PERSIST_UPDATE_BOOT_LOG_PATH,workspace,read_cap,&got);
 if(r!=1||got<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)return 0;
 size_t present=got/PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 if(present>PERSIST_UPDATE_BOOT_LOG_SLOTS)present=PERSIST_UPDATE_BOOT_LOG_SLOTS;
 struct persist_update_boot_entry found[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 for(size_t i=0;i<present;i++){
  struct persist_update_boot_entry e;
  if(boot_slot_decode(workspace+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,&e))
   found[count++]=e;
 }
 for(size_t i=1;i<count;i++){
  struct persist_update_boot_entry key=found[i];
  size_t j=i;
  while(j>0&&found[j-1].sequence>key.sequence){found[j]=found[j-1];j--;}
  found[j]=key;
 }
 size_t unique=0;
 for(size_t i=0;i<count;i++){
  if(unique&&found[unique-1].sequence==found[i].sequence)continue;
  found[unique++]=found[i];
 }
 count=unique;
 size_t n=count<max_entries?count:max_entries;
 for(size_t i=0;i<n;i++)out[i]=found[i];
 return n;
}
#define PERSIST_UPDATE_BOOT_REPORT_BUILD_CAP 1024u
#define PERSIST_UPDATE_BOOT_REPORT_OLD_MAX 8u
#define PERSIST_UPDATE_BOOT_REPORT_SHORT_MARKER "..."
static size_t report_put_text(char*out,size_t pos,size_t cap,const char*s){
 while(*s&&pos+1<cap)out[pos++]=*s++;
 return pos;
}
static size_t report_put_dec(char*out,size_t pos,size_t cap,uint32_t v){
 char tmp[10];size_t n=0;
 if(!v)tmp[n++]='0';
 while(v){tmp[n++]=(char)('0'+v%10u);v/=10u;}
 while(n&&pos+1<cap)out[pos++]=tmp[--n];
 return pos;
}
static size_t boot_report_entry_text(char*out,size_t cap,const struct persist_update_boot_entry*e){
 size_t pos=0;
 pos=report_put_text(out,pos,cap,"boot=");
 pos=report_put_dec(out,pos,cap,e->boot_step);
 pos=report_put_text(out,pos,cap," record=");
 pos=report_put_dec(out,pos,cap,e->sequence);
 pos=report_put_text(out,pos,cap," status=");
 pos=report_put_text(out,pos,cap,persist_update_status_code_name(e->code));
 out[pos]=0;
 return pos;
}
static size_t report_put_entry(char*out,size_t pos,size_t cap,
 const struct persist_update_boot_entry*e,size_t entry_limit){
 char line[192];
 size_t n=boot_report_entry_text(line,sizeof line,e);
 if(entry_limit&&n+1u>entry_limit){
  size_t limit=entry_limit;
  if(limit<5u)limit=5u;
  size_t keep=limit-4u;
  if(keep>n)keep=n;
  for(size_t i=0;i<keep&&pos+1u<cap;i++)out[pos++]=line[i];
  pos=report_put_text(out,pos,cap,PERSIST_UPDATE_BOOT_REPORT_SHORT_MARKER);
  if(pos+1u<cap)out[pos++]='\n';
  return pos;
 }
 for(size_t i=0;i<n&&pos+1u<cap;i++)out[pos++]=line[i];
 if(pos+1u<cap)out[pos++]='\n';
 return pos;
}
static size_t report_put_untrusted_notices(char*out,size_t pos,size_t cap,
 const struct boot_log_meta*meta){
 if(!meta)return pos;
 if(meta->unreadable)pos=report_put_text(out,pos,cap,"log=unreadable\n");
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS;i++){
  if(meta->bad_magic_mask&(unsigned char)(1u<<i)){
   pos=report_put_text(out,pos,cap,"log-slot=");
   pos=report_put_dec(out,pos,cap,(uint32_t)(i+1u));
   pos=report_put_text(out,pos,cap," skipped (bad magic)\n");
  }else if(meta->future_mask&(unsigned char)(1u<<i)){
   pos=report_put_text(out,pos,cap,"log-slot=");
   pos=report_put_dec(out,pos,cap,(uint32_t)(i+1u));
   pos=report_put_text(out,pos,cap," unread (newer firmware wrote it)\n");
  }
 }
 for(size_t i=0;i<meta->repeat_count;i++){
  pos=report_put_text(out,pos,cap,"log-record=");
  pos=report_put_dec(out,pos,cap,meta->repeat_seq[i]);
  pos=report_put_text(out,pos,cap," repeated; dropped\n");
 }
 return pos;
}
static size_t build_boot_report_text(char*out,size_t cap,uint32_t boot_step,uint32_t boot_sequence,
 enum persist_update_status status,enum persist_update_status selfcheck,const char*mismatch,
 const char*no_space,const char*unexpected,int log_wrapped,const struct boot_log_meta*log_meta,
 const struct persist_update_boot_entry*entries,size_t first,size_t count,
 size_t entry_limit){
 size_t pos=0;
 pos=report_put_text(out,pos,cap,"VORAMNIA BOOT REPORT\n");
 pos=report_put_text(out,pos,cap,"format=2\n");
 pos=report_put_text(out,pos,cap,"boot=");
 pos=report_put_dec(out,pos,cap,boot_step);
 pos=report_put_text(out,pos,cap,"\nrecord=");
 pos=report_put_dec(out,pos,cap,boot_sequence);
 pos=report_put_text(out,pos,cap,"\n");
 pos=report_put_text(out,pos,cap,"status=");
 pos=report_put_text(out,pos,cap,persist_update_status_code_name(status));
 pos=report_put_text(out,pos,cap,"\n");
 pos=report_put_text(out,pos,cap,"selfcheck=");
 pos=report_put_text(out,pos,cap,persist_update_status_code_name(selfcheck));
 pos=report_put_text(out,pos,cap,"\n");
 if(log_wrapped)pos=report_put_text(out,pos,cap,"log=wrapped\n");
 pos=report_put_untrusted_notices(out,pos,cap,log_meta);
 if(mismatch&&*mismatch){
  pos=report_put_text(out,pos,cap,mismatch);
  pos=report_put_text(out,pos,cap,"\n");
 }
 if(no_space&&*no_space){
  pos=report_put_text(out,pos,cap,"no-space=");
  pos=report_put_text(out,pos,cap,no_space);
  pos=report_put_text(out,pos,cap,"\n");
 }
 if(unexpected&&*unexpected){
  pos=report_put_text(out,pos,cap,"unexpected=");
  pos=report_put_text(out,pos,cap,unexpected);
  pos=report_put_text(out,pos,cap,"\n");
 }
 size_t history=count>first?count-first:0;
 pos=report_put_text(out,pos,cap,"history=");
 pos=report_put_dec(out,pos,cap,(uint32_t)history);
 pos=report_put_text(out,pos,cap,"\n");
 for(size_t i=first;i<count;i++)
  pos=report_put_entry(out,pos,cap,&entries[i],entry_limit);
 pos=report_put_text(out,pos,cap,"end\n");
 return pos;
}
static int report_path_present(const struct signed_update_io*io,const char*path){
 if(!io||!io->read_file||!path||!*path)return 0;
 unsigned char byte=0;
 size_t got=0;
 int r=io->read_file(io->ctx,path,&byte,1u,&got);
 return r!=0;
}
static int report_old_path_for(char*out,size_t cap,size_t index){
 if(!out||!cap)return 0;
 static const char base[]=PERSIST_UPDATE_BOOT_REPORT_OLD_PATH;
 size_t pos=0;
 for(size_t i=0;base[i];i++){
  if(pos+1u>=cap)return 0;
  out[pos++]=base[i];
 }
 if(index){
  if(pos+1u>=cap)return 0;
  out[pos++]='.';
  char tmp[12];
  size_t n=0;
  size_t v=index;
  while(v){tmp[n++]=(char)('0'+v%10u);v/=10u;}
  for(size_t i=n;i>0;i--){
   if(pos+1u>=cap)return 0;
   out[pos++]=tmp[i-1u];
  }
 }
 out[pos]=0;
 return 1;
}
static int preserve_unknown_report(const struct signed_update_io*io){
 if(!io||!io->rename_file||!io->read_file)return 0;
 char old0[PERSIST_UPDATE_PATH_CAP];
 if(!report_old_path_for(old0,sizeof old0,0))return 0;
 if(!report_path_present(io,old0))
  return io->rename_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_PATH,old0);
 size_t free_idx=0;
 char path[PERSIST_UPDATE_PATH_CAP];
 for(size_t i=1u;i<=PERSIST_UPDATE_BOOT_REPORT_OLD_MAX;i++){
  if(!report_old_path_for(path,sizeof path,i))return 0;
  if(!report_path_present(io,path)){free_idx=i;break;}
 }
 if(!free_idx)return 0;
 for(size_t k=free_idx;k>1u;k--){
  char from[PERSIST_UPDATE_PATH_CAP],to[PERSIST_UPDATE_PATH_CAP];
  if(!report_old_path_for(from,sizeof from,k-1u)||
     !report_old_path_for(to,sizeof to,k))return 0;
  if(!io->rename_file(io->ctx,from,to))return 0;
 }
 char old1[PERSIST_UPDATE_PATH_CAP];
 if(!report_old_path_for(old1,sizeof old1,1u))return 0;
 if(!io->rename_file(io->ctx,old0,old1))return 0;
 return io->rename_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_PATH,old0);
}
static int write_boot_report_file(const struct signed_update_io*io,uint32_t boot_step,uint32_t boot_sequence,
 enum persist_update_status status,enum persist_update_status selfcheck,const char*mismatch,
 const char*no_space,const char*unexpected,int log_wrapped,const struct boot_log_meta*log_meta,
 const struct boot_report_old*old_report,unsigned char*workspace,size_t cap){
 if(!io||!io->write_file||!io->rename_file||!io->delete_file)return 0;
 if(old_report&&old_report->kind==BOOT_REPORT_OLD_UNKNOWN){
  /* Keep the unknown report byte-for-byte before a new report can exist. */
  if(!preserve_unknown_report(io))return 0;
 }
 int legacy=old_report&&old_report->kind==BOOT_REPORT_OLD_LEGACY;
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_REPORT_UPGRADE_HISTORY];
 size_t count=0;
 if(legacy){
  struct persist_update_boot_entry log_entries[PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY];
  size_t log_count=0;
  if(workspace&&cap>=PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)
   log_count=persist_update_boot_log_read(io,log_entries,PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY,workspace,cap);
  size_t old_count=old_report->history_count;
  if(old_count>PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY)
   old_count=PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY;
  for(size_t i=0;i<old_count;i++){
   entries[count]=old_report->history[i];
   for(size_t j=0;j<log_count;j++){
    if(log_entries[j].sequence==entries[count].sequence){
     if(log_entries[j].boot_step)entries[count].boot_step=log_entries[j].boot_step;
     break;
    }
   }
   count++;
  }
  struct persist_update_boot_entry own;
  int have_own=0;
  for(size_t j=0;j<log_count;j++){
   if(log_entries[j].sequence==boot_sequence){own=log_entries[j];have_own=1;break;}
  }
  if(!have_own){
   own.sequence=boot_sequence;
   own.boot_step=boot_step;
   own.code=status;
   for(size_t j=0;j<8u;j++)own.payload_hash[j]=0;
   for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP;j++)own.detail[j]=0;
  }
  if(count<PERSIST_UPDATE_BOOT_REPORT_UPGRADE_HISTORY)entries[count++]=own;
 }else{
  if(workspace&&cap>=PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE)
   count=persist_update_boot_log_read(io,entries,PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY,workspace,cap);
 }
 uint32_t completed=0;
 for(size_t i=0;i<count;i++){
  if(boot_log_is_selfcheck(entries[i].code)){
   if(!entries[i].boot_step||entries[i].boot_step<completed+1u)
    entries[i].boot_step=completed+1u;
  }else{
   if(!entries[i].boot_step||entries[i].boot_step<=completed)
    entries[i].boot_step=completed+1u;
   completed=entries[i].boot_step;
  }
 }
 char text[PERSIST_UPDATE_BOOT_REPORT_BUILD_CAP];
 size_t cap_limit=PERSIST_UPDATE_BOOT_REPORT_CAP;
 size_t first=0,len=0;
 size_t entry_limit=boot_report_entry_max_override();
 for(;;){
  len=build_boot_report_text(text,sizeof text,boot_step,boot_sequence,status,selfcheck,mismatch,
   no_space,unexpected,log_wrapped,log_meta,entries,first,count,entry_limit);
  if(len<=cap_limit)break;
  if(first+1u<count){first++;continue;}
  if(first<count){
   size_t base_len=build_boot_report_text(text,sizeof text,boot_step,boot_sequence,status,selfcheck,
    mismatch,no_space,unexpected,log_wrapped,log_meta,entries,count,count,0);
   if(base_len>=cap_limit)return 0;
   size_t budget=cap_limit-base_len;
   if(entry_limit&&entry_limit<budget)budget=entry_limit;
   if(budget<5u)return 0;
   len=build_boot_report_text(text,sizeof text,boot_step,boot_sequence,status,selfcheck,mismatch,
    no_space,unexpected,log_wrapped,log_meta,entries,first,count,budget);
  }
  break;
 }
 if(len>cap_limit)return 0;
 if(!io->write_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH,
                    (const unsigned char*)text,len)){
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
  return 0;
 }
 if(!io->rename_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH,PERSIST_UPDATE_BOOT_REPORT_PATH)){
  (void)io->delete_file(io->ctx,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
  return 0;
 }
 return 1;
}

static size_t log_put_text(char*out,size_t pos,size_t cap,const char*s){
 while(*s&&pos+1<cap)out[pos++]=*s++;
 out[pos]=0;return pos;
}
static size_t log_put_dec(char*out,size_t pos,size_t cap,uint32_t v){
 char tmp[10];size_t n=0;
 if(!v)tmp[n++]='0';
 while(v){tmp[n++]=(char)('0'+v%10u);v/=10u;}
 while(n&&pos+1<cap)out[pos++]=tmp[--n];
 out[pos]=0;return pos;
}
static size_t log_put_hex8(char*out,size_t pos,size_t cap,const unsigned char*hash8){
 static const char digits[]="0123456789abcdef";
 for(size_t i=0;i<8&&pos+2<cap;i++){
  out[pos++]=digits[hash8[i]>>4];out[pos++]=digits[hash8[i]&15u];
 }
 out[pos]=0;return pos;
}
void persist_update_boot_log_dump(const struct signed_update_io*io,void (*emit)(void*,const char*),void *emit_ctx,
 unsigned char*workspace,size_t cap){
 if(!emit)return;
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=persist_update_boot_log_read(io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,workspace,cap);
 if(!count){emit(emit_ctx,"BOOT.LOG: no valid slots\n");return;}
 for(size_t i=0;i<count;i++){
  char line[256];size_t pos=0;line[0]=0;
  pos=log_put_text(line,pos,sizeof line,"seq=");
  pos=log_put_dec(line,pos,sizeof line,entries[i].sequence);
  pos=log_put_text(line,pos,sizeof line," code=");
  pos=log_put_text(line,pos,sizeof line,persist_update_status_code_name(entries[i].code));
  pos=log_put_text(line,pos,sizeof line," hash=");
  pos=log_put_hex8(line,pos,sizeof line,entries[i].payload_hash);
  if(entries[i].detail[0]){
   pos=log_put_text(line,pos,sizeof line," detail=");
   pos=log_put_text(line,pos,sizeof line,entries[i].detail);
  }
  log_put_text(line,pos,sizeof line,"\n");
  emit(emit_ctx,line);
 }
}

static size_t dry_put_text(char*out,size_t cap,size_t pos,const char*text){
 if(out&&cap){
  while(text&&*text&&pos+1u<cap)out[pos++]=*text++;
  out[pos<cap?pos:cap-1u]=0;
 }
 return pos;
}
static void dry_emit_text(void (*emit)(void*,const char*),void*ctx,const char*text){
 if(emit&&text)emit(ctx,text);
}
static void dry_emit_fail(void (*emit)(void*,const char*),void*ctx,const char*prefix,
 enum persist_update_status status){
 char line[256];
 size_t pos=dry_put_text(line,sizeof line,0,prefix);
 pos=dry_put_text(line,sizeof line,pos,persist_update_status_code_name(status));
 dry_put_text(line,sizeof line,pos,"\n");
 dry_emit_text(emit,ctx,line);
}
static void dry_emit_blocker(void (*emit)(void*,const char*),void*ctx,const char*blocker){
 char line[128];
 size_t pos=dry_put_text(line,sizeof line,0,"blocker=");
 pos=dry_put_text(line,sizeof line,pos,blocker);
 dry_put_text(line,sizeof line,pos,"\n");
 dry_emit_text(emit,ctx,line);
}
static enum persist_update_status dry_finish_blocked(void (*emit)(void*,const char*),void*ctx,
 const char*blocker,enum persist_update_status status){
 dry_emit_blocker(emit,ctx,blocker);
 dry_emit_text(emit,ctx,"result: BLOCKED (no files changed)\n");
 return status;
}

enum persist_update_status persist_update_dry_run(const struct signed_update_io*io,const char*staging_path,
 const char*target_path,unsigned char*workspace,size_t cap,
 void (*emit)(void*,const char*),void*emit_ctx){
 dry_emit_text(emit,emit_ctx,"VORAMNIA PERSISTENT UPDATE DRY RUN\n");
 dry_emit_text(emit,emit_ctx,"read-only: no file write, rename, or delete is performed\n");
 if(!io||!io->read_file||!staging_path||!*staging_path||!target_path||!*target_path||!workspace||!cap){
  dry_emit_blocker(emit,emit_ctx,"storage unavailable");
  dry_emit_text(emit,emit_ctx,"result: BLOCKED (no files changed)\n");
  return PU_IO_ERROR;
 }
 if(io->store_state){
  int state=io->store_state(io->ctx,PERSIST_UPDATE_STAGING_DIR);
  if(state==2){
   dry_emit_fail(emit,emit_ctx,"step 1 check staging writable: FAILED ",PU_STAGING_READ_ONLY);
   return dry_finish_blocked(emit,emit_ctx,"staging read-only",PU_STAGING_READ_ONLY);
  }
  if(state==1){
   dry_emit_fail(emit,emit_ctx,"step 1 check staging writable: FAILED ",PU_NO_SPACE);
   return dry_finish_blocked(emit,emit_ctx,"not enough space",PU_NO_SPACE);
  }
 }
 dry_emit_text(emit,emit_ctx,"step 1 check staging writable: OK\n");
 size_t got=0;
 int tr=io->read_file(io->ctx,target_path,workspace,cap,&got);
 if(tr==-2){
  dry_emit_fail(emit,emit_ctx,"step 2 read target: FAILED ",PU_TOO_LARGE);
  return dry_finish_blocked(emit,emit_ctx,"target record too large",PU_TOO_LARGE);
 }
 if(tr<0){
  dry_emit_fail(emit,emit_ctx,"step 2 read target: FAILED ",PU_IO_ERROR);
  return dry_finish_blocked(emit,emit_ctx,"target read failed",PU_IO_ERROR);
 }
 if(tr==0){
  dry_emit_text(emit,emit_ctx,"step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: ABSENT\n");
  dry_emit_text(emit,emit_ctx,"step 3 verify target record: SKIPPED (target absent)\n");
 }else{
  dry_emit_text(emit,emit_ctx,"step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n");
  size_t old_len=0;
  if(got>=8u&&equal(workspace,(const unsigned char*)PERSIST_UPDATE_MAGIC,8u)){
   enum persist_update_status ts=persist_update_verify(io,target_path,workspace,cap,&old_len);
   if(ts!=PU_OK){
    dry_emit_fail(emit,emit_ctx,"step 3 verify target record: FAILED ",ts);
    return dry_finish_blocked(emit,emit_ctx,"target record invalid",ts);
   }
  }else{
   if(!got){
    dry_emit_fail(emit,emit_ctx,"step 3 verify target record: FAILED ",PU_BAD_HEADER);
    return dry_finish_blocked(emit,emit_ctx,"target record invalid",PU_BAD_HEADER);
   }
   if(got>SIGNED_UPDATE_PAYLOAD_LIMIT){
    dry_emit_fail(emit,emit_ctx,"step 3 verify target record: FAILED ",PU_TOO_LARGE);
    return dry_finish_blocked(emit,emit_ctx,"target record invalid",PU_TOO_LARGE);
   }
   old_len=got;
  }
  dry_emit_text(emit,emit_ctx,"step 3 verify target record: OK\n");
  int reason=io->io_failure_reason?io->io_failure_reason(io->ctx,PERSIST_UPDATE_PREV_PATH):0;
  if(reason==1){
   dry_emit_fail(emit,emit_ctx,"step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: FAILED ",PU_NO_SPACE);
   return dry_finish_blocked(emit,emit_ctx,"not enough space",PU_NO_SPACE);
  }
  if(reason==2){
   dry_emit_fail(emit,emit_ctx,"step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: FAILED ",PU_STAGING_READ_ONLY);
   return dry_finish_blocked(emit,emit_ctx,"staging read-only",PU_STAGING_READ_ONLY);
  }
  if(reason!=0){
   dry_emit_fail(emit,emit_ctx,"step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: FAILED ",PU_SHORT_WRITE);
   return dry_finish_blocked(emit,emit_ctx,"backup not writable",PU_SHORT_WRITE);
  }
  dry_emit_text(emit,emit_ctx,"step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: OK\n");
  uint64_t free_bytes=0;
  int have_free=io->free_bytes&&io->free_bytes(io->ctx,&free_bytes);
  if(have_free&&free_bytes<(uint64_t)PERSIST_UPDATE_HEADER_SIZE+(uint64_t)old_len){
   dry_emit_fail(emit,emit_ctx,"step 5 check backup space: FAILED ",PU_NO_SPACE);
   return dry_finish_blocked(emit,emit_ctx,"not enough space",PU_NO_SPACE);
  }
  dry_emit_text(emit,emit_ctx,"step 5 check backup space: OK\n");
 }
 size_t new_len=0;
 enum persist_update_status ps=persist_update_verify(io,staging_path,workspace,cap,&new_len);
 if(ps!=PU_OK){
  dry_emit_fail(emit,emit_ctx,"step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: FAILED ",ps);
  if(ps==PU_NOT_STAGED)return dry_finish_blocked(emit,emit_ctx,"missing package",ps);
  if(ps==PU_BAD_CHECKSUM)return dry_finish_blocked(emit,emit_ctx,"bad package hash",ps);
  return dry_finish_blocked(emit,emit_ctx,"invalid package",ps);
 }
 dry_emit_text(emit,emit_ctx,"step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: OK\n");
 char mismatch[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
 enum persist_update_status cs=check_staging_consistency(io,target_path,workspace,cap,mismatch,sizeof mismatch);
 if(cs!=PU_OK){
  dry_emit_fail(emit,emit_ctx,"step 7 check staging consistency: FAILED ",cs);
  return dry_finish_blocked(emit,emit_ctx,"staging state mismatch",cs);
 }
 dry_emit_text(emit,emit_ctx,"step 7 check staging consistency: OK\n");
 uint64_t free_bytes=0;
 int have_free=io->free_bytes&&io->free_bytes(io->ctx,&free_bytes);
 if(have_free){
  uint64_t temp_total=(uint64_t)PERSIST_UPDATE_HEADER_SIZE+(uint64_t)new_len;
  if(free_bytes<temp_total||free_bytes-temp_total<PERSIST_UPDATE_MARKER_SIZE){
   dry_emit_fail(emit,emit_ctx,"step 8 check target temp and marker space: FAILED ",PU_NO_SPACE);
   return dry_finish_blocked(emit,emit_ctx,"not enough space",PU_NO_SPACE);
  }
 }
 dry_emit_text(emit,emit_ctx,"step 8 check target temp and marker space: OK\n");
 dry_emit_text(emit,emit_ctx,"step 9 would delete leftover target temp VORAMNIA/INCOMING/BOOTX64.EFI.TMP if present: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"step 10 would write backup VORAMNIA/STAGING/PREV.BIN: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"step 11 would write target temp VORAMNIA/INCOMING/BOOTX64.EFI.TMP: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"step 12 would rename VORAMNIA/INCOMING/BOOTX64.EFI.TMP to VORAMNIA/INCOMING/BOOTX64.EFI: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"step 13 would verify target VORAMNIA/INCOMING/BOOTX64.EFI: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"step 14 would write marker VORAMNIA/STAGING/APPLIED.MKR: NOT DONE (dry run)\n");
 dry_emit_text(emit,emit_ctx,"result: READY (no files changed)\n");
 return PU_OK;
}

const char *persist_update_status_code_name(enum persist_update_status status){
 switch(status){
 case PU_OK:return "PU_OK";
 case PU_IO_ERROR:return "PU_IO_ERROR";
 case PU_TOO_LARGE:return "PU_TOO_LARGE";
 case PU_SHORT_WRITE:return "PU_SHORT_WRITE";
 case PU_READBACK_MISMATCH:return "PU_READBACK_MISMATCH";
 case PU_BAD_CHECKSUM:return "PU_BAD_CHECKSUM";
 case PU_TRUNCATED:return "PU_TRUNCATED";
 case PU_BAD_HEADER:return "PU_BAD_HEADER";
 case PU_NOT_STAGED:return "PU_NOT_STAGED";
 case PU_APPLIED:return "PU_APPLIED";
 case PU_RESTORED_PREV:return "PU_RESTORED_PREV";
 case PU_NO_BACKUP:return "PU_NO_BACKUP";
 case PU_ROLLED_BACK:return "PU_ROLLED_BACK";
 case PU_ROLLBACK_NO_BACKUP:return "PU_ROLLBACK_NO_BACKUP";
 case PU_ROLLBACK_BACKUP_MISMATCH:return "PU_ROLLBACK_BACKUP_MISMATCH";
 case PU_ROLLBACK_BAD_REQUEST:return "PU_ROLLBACK_BAD_REQUEST";
 case PU_ROLLBACK_OLD_FORMAT:return "PU_ROLLBACK_OLD_FORMAT";
 case PU_ROLLBACK_CURRENT:return "PU_ROLLBACK_CURRENT";
 case PU_SC_CLEAN:return "PU_SC_CLEAN";
 case PU_SC_REMOVED_TMP:return "PU_SC_REMOVED_TMP";
 case PU_SC_REMOVED_REQUEST:return "PU_SC_REMOVED_REQUEST";
 case PU_SC_REMOVED_ORPHAN_PST:return "PU_SC_REMOVED_ORPHAN_PST";
 case PU_SC_REMOVED_PREV:return "PU_SC_REMOVED_PREV";
 case PU_SC_UNEXPECTED_FILE:return "PU_SC_UNEXPECTED_FILE";
 case PU_SC_KEPT_PREV_UNVERIFIED:return "PU_SC_KEPT_PREV_UNVERIFIED";
 case PU_SC_KEPT_PREV_IN_USE:return "PU_SC_KEPT_PREV_IN_USE";
 case PU_SC_DELETE_FAILED:return "PU_SC_DELETE_FAILED";
 case PU_SC_SCAN_FAILED:return "PU_SC_SCAN_FAILED";
 case PU_STATE_MISMATCH:return "PU_STATE_MISMATCH";
 case PU_NO_SPACE:return "PU_NO_SPACE";
 case PU_STAGING_READ_ONLY:return "PU_STAGING_READ_ONLY";
 default:return "PU_UNKNOWN";
 }
}

const char *persist_update_status_text(enum persist_update_status status){
 switch(status){
 case PU_OK:return "UPDATE STAGED AND READ-BACK VERIFIED";
 case PU_IO_ERROR:return "UPDATE STORE I/O ERROR - NOT APPLIED";
 case PU_TOO_LARGE:return "UPDATE LENGTH OVER LIMIT - NOT APPLIED";
 case PU_SHORT_WRITE:return "STAGING WRITE SHORT - NOT APPLIED";
 case PU_READBACK_MISMATCH:return "STAGING READ-BACK MISMATCH - NOT APPLIED";
 case PU_BAD_CHECKSUM:return "STAGING CHECKSUM MISMATCH - NOT APPLIED";
 case PU_TRUNCATED:return "STAGING RECORD TRUNCATED - NOT APPLIED";
 case PU_BAD_HEADER:return "STAGING HEADER INVALID - NOT APPLIED";
 case PU_NOT_STAGED:return "NO VERIFIED STAGED UPDATE - APPLY REFUSED";
 case PU_APPLIED:return "STAGED UPDATE APPLIED AND VERIFIED";
 case PU_RESTORED_PREV:return "PREVIOUS UPDATE RESTORED AFTER FAILED CHECK";
 case PU_NO_BACKUP:return "TARGET INVALID AND NO VERIFIED BACKUP - TARGET NOT CHANGED";
 case PU_ROLLED_BACK:return "ROLLBACK REQUEST APPLIED - PREVIOUS UPDATE RESTORED";
 case PU_ROLLBACK_NO_BACKUP:return "ROLLBACK REFUSED - NO PREVIOUS BACKUP";
 case PU_ROLLBACK_BACKUP_MISMATCH:return "ROLLBACK REFUSED - BACKUP CHECKSUM DOES NOT MATCH REQUEST";
 case PU_ROLLBACK_BAD_REQUEST:return "ROLLBACK REFUSED - REQUEST MALFORMED OR TORN";
 case PU_ROLLBACK_OLD_FORMAT:return "ROLLBACK REFUSED - REQUEST OLDER THAN NAMED RECORD FORMAT";
 case PU_ROLLBACK_CURRENT:return "ROLLBACK REFUSED - REQUEST NAMES CURRENT TARGET";
 case PU_SC_CLEAN:return "STAGING SELF-CHECK CLEAN - NOTHING TO REMOVE";
 case PU_SC_REMOVED_TMP:return "STAGING SELF-CHECK REMOVED LEFTOVER TMP FILE";
 case PU_SC_REMOVED_REQUEST:return "STAGING SELF-CHECK REMOVED REFUSED ROLLBACK REQUEST";
 case PU_SC_REMOVED_ORPHAN_PST:return "STAGING SELF-CHECK REMOVED ORPHANED PST RECORD";
 case PU_SC_REMOVED_PREV:return "STAGING SELF-CHECK REMOVED UNNEEDED PREV BACKUP";
 case PU_SC_UNEXPECTED_FILE:return "STAGING SELF-CHECK FOUND UNEXPECTED FILE - LEFT ALONE";
 case PU_SC_KEPT_PREV_UNVERIFIED:return "STAGING SELF-CHECK KEPT PREV - TARGET NOT VERIFIED AND COMPLETE";
 case PU_SC_KEPT_PREV_IN_USE:return "STAGING SELF-CHECK KEPT PREV - USED BY THIS BOOT";
 case PU_SC_DELETE_FAILED:return "STAGING SELF-CHECK REMOVAL FAILED - STOPPED";
 case PU_SC_SCAN_FAILED:return "STAGING SELF-CHECK SCAN FAILED - NOTHING REMOVED";
 case PU_STATE_MISMATCH:return "STAGING STATE MISMATCH - NO APPLY, RESTORE, OR DELETE";
 case PU_NO_SPACE:return "STAGING STORE FULL - TARGET AND BACKUP UNCHANGED";
 case PU_STAGING_READ_ONLY:return "STAGING STORE READ-ONLY - NOTHING CHANGED";
 default:return "UNKNOWN STAGED UPDATE STATUS";
 }
}
