#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "disk_update_io.h"
#include "persist_update.h"
#include "update_manifest.h"

/* Host-test only harness. Each boot step runs in a separate exec'd child
 * process and all state moves through directory-backed signed_update_io files.
 * Production builds do not compile this file. */
#define TARGET_PATH "VORAMNIA/INCOMING/BOOTX64.EFI"
#define TARGET_TEMP_PATH "VORAMNIA/INCOMING/BOOTX64.EFI.TMP"
#define PAYLOAD_LEN 256u
#define TARGET_RECORD_LEN (PERSIST_UPDATE_HEADER_SIZE + PAYLOAD_LEN)
#define PARTIAL_TARGET_TEMP_LEN 64u

static unsigned char workspace[PERSIST_UPDATE_WORKSPACE_SIZE];
static unsigned char old_payload[PAYLOAD_LEN];
static unsigned char new_payload[PAYLOAD_LEN];
static unsigned char old_hash[8];
static unsigned char new_hash[8];
static unsigned char zero_hash[8];
static char self_exe[DISK_UPDATE_IO_PATH_CAP];

static void make_payload(unsigned char *out,size_t len,unsigned seed){
 for(size_t i=0;i<len;i++)out[i]=(unsigned char)(seed+i*3u+(i>>3));
}
static void hash8_of(const unsigned char *payload,size_t len,unsigned char out[8]){
 unsigned char digest[32];
 update_sha256(payload,len,digest);
 memcpy(out,digest,8);
}
static void build_marker(unsigned char out[PERSIST_UPDATE_MARKER_SIZE],
 const unsigned char *payload,size_t len){
 memset(out,0,PERSIST_UPDATE_MARKER_SIZE);
 memcpy(out,PERSIST_UPDATE_MARKER_MAGIC,8);
 out[8]=(unsigned char)PERSIST_UPDATE_MARKER_VERSION;
 update_sha256(payload,len,out+12);
}
static void build_rollback_request(unsigned char out[PERSIST_UPDATE_ROLLBACK_HEADER_SIZE],
 const unsigned char *payload,size_t len){
 memset(out,0,PERSIST_UPDATE_ROLLBACK_HEADER_SIZE);
 memcpy(out,PERSIST_UPDATE_ROLLBACK_MAGIC,8);
 out[8]=(unsigned char)PERSIST_UPDATE_ROLLBACK_VERSION;
 out[12]=(unsigned char)PERSIST_UPDATE_VERSION;
 update_sha256(payload,len,out+16);
}
static void put_le32_bytes(unsigned char *p,uint32_t v){
 p[0]=(unsigned char)(v&0xffu);
 p[1]=(unsigned char)((v>>8)&0xffu);
 p[2]=(unsigned char)((v>>16)&0xffu);
 p[3]=(unsigned char)((v>>24)&0xffu);
}
static uint32_t get_le32_bytes(const unsigned char *p){
 return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void build_target_record_prefix(const unsigned char *payload,size_t len,
 unsigned char *out,size_t out_len){
 assert(out&&out_len>0&&out_len<=PERSIST_UPDATE_HEADER_SIZE+len);
 memset(out,0,out_len);
 memcpy(out,PERSIST_UPDATE_MAGIC,8);
 put_le32_bytes(out+8,PERSIST_UPDATE_VERSION);
 put_le32_bytes(out+12,(uint32_t)len);
 update_sha256(payload,len,out+16);
 if(out_len>PERSIST_UPDATE_HEADER_SIZE)
  memcpy(out+PERSIST_UPDATE_HEADER_SIZE,payload,out_len-PERSIST_UPDATE_HEADER_SIZE);
}
static void build_log_slot(unsigned char slot[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE],uint32_t seq,
 uint32_t boot_step,enum persist_update_status code,const unsigned char hash8[8],const char *detail){
 memset(slot,0,PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 memcpy(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8);
 put_le32_bytes(slot+8,PERSIST_UPDATE_BOOT_LOG_VERSION);
 put_le32_bytes(slot+12,seq);
 put_le32_bytes(slot+16,(uint32_t)code);
 put_le32_bytes(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET,boot_step);
 if(hash8)memcpy(slot+20,hash8,8);
 if(detail&&*detail){
  size_t n=0;
  while(detail[n]&&n+1<PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP)n++;
  memcpy(slot+PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET,detail,n);
 }
 uint32_t h=2166136261u;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++){
  unsigned char b=(i>=28u&&i<32u)?0:slot[i];
  h^=b;h*=16777619u;
 }
 put_le32_bytes(slot+28,h);
}
/* The older writer had no boot-step field at offset 128; bytes 128..511
 * stayed zero and the checksum covered that whole zero-filled padding. */
static void build_future_log_slot(unsigned char slot[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE],
 uint32_t version,uint32_t seq){
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++)
  slot[i]=(unsigned char)(0xA5u^(unsigned char)i);
 memcpy(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8);
 put_le32_bytes(slot+8,version);
 put_le32_bytes(slot+12,seq);
 put_le32_bytes(slot+16,(uint32_t)PU_OK);
 for(size_t i=0;i<8;i++)slot[20+i]=(unsigned char)(0x10u+i);
 put_le32_bytes(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET,seq);
 put_le32_bytes(slot+28,0x12345678u);
}
static void build_old_log_slot(unsigned char slot[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE],
 uint32_t seq,enum persist_update_status code,const unsigned char hash8[8]){
 memset(slot,0,PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 memcpy(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8);
 put_le32_bytes(slot+8,PERSIST_UPDATE_BOOT_LOG_VERSION);
 put_le32_bytes(slot+12,seq);
 put_le32_bytes(slot+16,(uint32_t)code);
 if(hash8)memcpy(slot+20,hash8,8);
 uint32_t h=2166136261u;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;i++){
  unsigned char b=(i>=28u&&i<32u)?0:slot[i];
  h^=b;h*=16777619u;
 }
 put_le32_bytes(slot+28,h);
}
static void init_io(struct disk_update_io *d,const char *root){
 assert(disk_update_io_init(d,root));
}
static void write_hand_file(const char *root,const char *path,const void *data,size_t len){
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.write_file(d.io.ctx,path,(const unsigned char*)data,len));
}
static void prepare_installed_hand(const char *root,int with_prev){
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 write_hand_file(root,TARGET_PATH,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 write_hand_file(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 if(with_prev)write_hand_file(root,PERSIST_UPDATE_PREV_PATH,record,sizeof record);
}
static void read_required(const char *root,const char *rel,unsigned char *buf,size_t cap,size_t *got);
static void expect_file_bytes(const char *root,const char *path,
 const unsigned char *expected,size_t len){
 unsigned char buf[PERSIST_UPDATE_BOOT_LOG_CAP+1024u];
 size_t got=0;
 read_required(root,path,buf,sizeof buf,&got);
 assert(got==len);
 assert(!memcmp(buf,expected,len));
}

static void prepare_installed(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 assert(persist_update_write(&d.io,TARGET_PATH,old_payload,sizeof old_payload,
                             workspace,sizeof workspace)==PU_OK);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,sizeof old_payload);
 assert(d.io.write_file(d.io.ctx,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker));
}
static void prepare_raw(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.write_file(d.io.ctx,TARGET_PATH,old_payload,sizeof old_payload));
}
static void write_rollback_request(const char *root,const unsigned char *payload,size_t len){
 struct disk_update_io d;
 init_io(&d,root);
 unsigned char request[PERSIST_UPDATE_ROLLBACK_HEADER_SIZE];
 build_rollback_request(request,payload,len);
 assert(d.io.write_file(d.io.ctx,PERSIST_UPDATE_ROLLBACK_PATH,request,sizeof request));
}
static void corrupt_target_one_byte(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 unsigned char buf[4096];
 size_t got=0;
 assert(d.io.read_file(d.io.ctx,TARGET_PATH,buf,sizeof buf,&got)==1);
 assert(got>PERSIST_UPDATE_HEADER_SIZE+10u);
 buf[PERSIST_UPDATE_HEADER_SIZE+10u]^=0x55;
 assert(d.io.write_file(d.io.ctx,TARGET_PATH,buf,got));
}

static int child_boot(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 (void)persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck);
 return 0;
}
static int child_boot_apply(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 if(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                         workspace,sizeof workspace)!=PU_OK)return 20;
 size_t len=0;
 if(persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                         workspace,sizeof workspace,&len)!=PU_APPLIED)return 21;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_OK)
  return 22;
 return 0;
}
static int child_boot_apply_rollback_ready(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_OK)
  return 30;
 if(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                         workspace,sizeof workspace)!=PU_OK)return 31;
 if(persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                         workspace,sizeof workspace,&len)!=PU_APPLIED)return 32;
 return 0;
}
static int child_boot_apply_crash(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_NO_BACKUP)
  return 40;
 if(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                         workspace,sizeof workspace)!=PU_OK)return 41;
 d.kill_before_rename_from=TARGET_TEMP_PATH;
 d.kill_before_rename_to=TARGET_PATH;
 (void)persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                            workspace,sizeof workspace,&len);
 return 42;
}
static int child_boot_apply_crash_partial(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_NO_BACKUP)
  return 50;
 if(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                         workspace,sizeof workspace)!=PU_OK)return 51;
 d.kill_partial_write_path=TARGET_TEMP_PATH;
 d.kill_partial_write_bytes=PARTIAL_TARGET_TEMP_LEN;
 (void)persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                            workspace,sizeof workspace,&len);
 return 52;
}

static int spawn_child_code(const char *subcommand,const char *root);
static void spawn_child(const char *subcommand,const char *root){
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  char *const args[]={self_exe,(char*)subcommand,(char*)root,0};
  execv(self_exe,args);
  _exit(127);
 }
 int status=0;
 while(waitpid(pid,&status,0)<0){
  if(errno!=EINTR)assert(0);
 }
 if(!WIFEXITED(status)||WEXITSTATUS(status)!=0){
  fprintf(stderr,"child %s failed: status=0x%x\n",subcommand,(unsigned)status);
  assert(0);
 }
}
static void spawn_child_entry_max(const char *subcommand,const char *root,size_t entry_max){
 char value[32];
 int n=snprintf(value,sizeof value,"%zu",entry_max);
 assert(n>0&&(size_t)n<sizeof value);
 assert(setenv("VORAMNIA_REPORT_ENTRY_MAX",value,1)==0);
 spawn_child(subcommand,root);
 assert(unsetenv("VORAMNIA_REPORT_ENTRY_MAX")==0);
}
static void spawn_killed_child(const char *subcommand,const char *root){
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  char *const args[]={self_exe,(char*)subcommand,(char*)root,0};
  execv(self_exe,args);
  _exit(127);
 }
 int status=0;
 while(waitpid(pid,&status,0)<0){
  if(errno!=EINTR)assert(0);
 }
 assert(WIFSIGNALED(status));
 assert(WTERMSIG(status)==SIGKILL);
}

struct expected_entry {
 uint32_t sequence;
 enum persist_update_status code;
 unsigned char hash[8];
 const char *detail;
};
static void add_expected_seq(struct expected_entry *list,size_t *count,uint32_t sequence,
 enum persist_update_status code,const unsigned char *hash,const char *detail){
 assert(*count<PERSIST_UPDATE_BOOT_LOG_SLOTS);
 list[*count].sequence=sequence;
 list[*count].code=code;
 if(hash)memcpy(list[*count].hash,hash,8);
 else memset(list[*count].hash,0,8);
 list[*count].detail=detail;
 (*count)++;
}
static void add_expected(struct expected_entry *list,size_t *count,
 enum persist_update_status code,const unsigned char *hash,const char *detail){
 uint32_t sequence=(*count==0)?1u:list[*count-1].sequence+1u;
 add_expected_seq(list,count,sequence,code,hash,detail);
}
static int is_selfcheck_event(enum persist_update_status code){
 return code>=PU_SC_CLEAN&&code<=PU_SC_SCAN_FAILED;
}
static void expect_status_sequence(const struct expected_entry *entries,size_t count,
 const enum persist_update_status *codes,size_t boot_count){
 size_t seen=0;
 for(size_t i=0;i<count;i++){
  if(is_selfcheck_event(entries[i].code))continue;
  assert(seen<boot_count);
  assert(entries[i].code==codes[seen]);
  seen++;
 }
 assert(seen==boot_count);
}

static void read_required(const char *root,const char *rel,unsigned char *buf,size_t cap,size_t *got){
 struct disk_update_io d;
 init_io(&d,root);
 int r=d.io.read_file(d.io.ctx,rel,buf,cap,got);
 assert(r==1);
}
static void expect_absent(const char *root,const char *rel){
 struct disk_update_io d;
 init_io(&d,root);
 unsigned char buf[16];
 size_t got=0;
 int r=d.io.read_file(d.io.ctx,rel,buf,sizeof buf,&got);
 assert(r==0);
}
static void assert_log_file_size(const char *root,size_t expected){
 unsigned char buf[PERSIST_UPDATE_BOOT_LOG_CAP+1024u];
 size_t got=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,buf,sizeof buf,&got);
 assert(got==expected);
}
static void expect_report(const char *root,const char *expected){
 unsigned char buf[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,buf,sizeof buf,&got);
 size_t len=strlen(expected);
 assert(got==len);
 assert(!memcmp(buf,expected,len));
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
}
struct log_capture { char text[4096]; size_t len; };
static void capture_emit(void *ctx,const char *text){
 struct log_capture *c=ctx;
 size_t n=strlen(text);
 assert(c->len+n+1<sizeof c->text);
 memcpy(c->text+c->len,text,n);
 c->len+=n;
 c->text[c->len]=0;
}
static void expect_boot_log(const char *root,const struct expected_entry *expected,size_t expected_count){
 struct disk_update_io d;
 init_io(&d,root);
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=persist_update_boot_log_read(&d.io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                           workspace,sizeof workspace);
 assert(count==expected_count);
 char expected_dump[4096];
 size_t pos=0;
 for(size_t i=0;i<count;i++){
  assert(entries[i].sequence==expected[i].sequence);
  assert(entries[i].code==expected[i].code);
  assert(!memcmp(entries[i].payload_hash,expected[i].hash,8));
  const char *detail=expected[i].detail?expected[i].detail:"";
  assert(!strcmp(entries[i].detail,detail));
  int n=snprintf(expected_dump+pos,sizeof expected_dump-pos,"seq=%u code=%s hash=",
                 (unsigned)entries[i].sequence,persist_update_status_code_name(entries[i].code));
  assert(n>0&&(size_t)n<sizeof expected_dump-pos);
  pos+=(size_t)n;
  for(unsigned j=0;j<8;j++){
   n=snprintf(expected_dump+pos,sizeof expected_dump-pos,"%02x",entries[i].payload_hash[j]);
   assert(n==2);
   pos+=(size_t)n;
  }
  if(*detail){
   n=snprintf(expected_dump+pos,sizeof expected_dump-pos," detail=%s",detail);
   assert(n>0&&(size_t)n<sizeof expected_dump-pos);
   pos+=(size_t)n;
  }
  n=snprintf(expected_dump+pos,sizeof expected_dump-pos,"\n");
  assert(n==1);
  pos+=(size_t)n;
 }
 struct log_capture actual={0};
 persist_update_boot_log_dump(&d.io,capture_emit,&actual,workspace,sizeof workspace);
 if(expected_count==0){
  static const char empty_dump[]="BOOT.LOG: no valid slots\n";
  assert(actual.len==sizeof empty_dump-1u);
  assert(!memcmp(actual.text,empty_dump,sizeof empty_dump-1u));
  return;
 }
 assert(actual.len==pos);
 assert(!memcmp(actual.text,expected_dump,pos));
}

static void assert_record_payload(const char *root,const char *path,
 const unsigned char *payload,size_t len){
 struct disk_update_io d;
 init_io(&d,root);
 size_t verified=0;
 assert(persist_update_verify(&d.io,path,workspace,sizeof workspace,&verified)==PU_OK);
 assert(verified==len);
 unsigned char digest[32];
 update_sha256(payload,len,digest);
 assert(!memcmp(workspace+16,digest,32));
}
static void assert_marker_payload(const char *root,const unsigned char *payload,size_t len){
 struct disk_update_io d;
 init_io(&d,root);
 unsigned char buf[PERSIST_UPDATE_MARKER_SIZE];
 size_t got=0;
 assert(d.io.read_file(d.io.ctx,PERSIST_UPDATE_MARKER_PATH,buf,sizeof buf,&got)==1);
 assert(got==sizeof buf);
 unsigned char expected[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(expected,payload,len);
 assert(!memcmp(buf,expected,sizeof buf));
}

struct name_list { char names[16][64]; size_t count; };
static void collect_name(void *ctx,const char *name){
 struct name_list *list=ctx;
 assert(list->count<16);
 if(!strcmp(name,"BOOT.LOG")||!strcmp(name,"BOOT.RPT"))return;
 size_t n=strlen(name);
 assert(n<64);
 memcpy(list->names[list->count],name,n+1);
 list->count++;
}
static void list_record_names(const char *root,struct name_list *out){
 memset(out,0,sizeof *out);
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.list_dir(d.io.ctx,PERSIST_UPDATE_STAGING_DIR,collect_name,out));
 for(size_t i=1;i<out->count;i++){
  char key[64];
  memcpy(key,out->names[i],sizeof key);
  size_t j=i;
  while(j>0&&strcmp(out->names[j-1],key)>0){
   memcpy(out->names[j],out->names[j-1],sizeof out->names[j]);
   j--;
  }
  memcpy(out->names[j],key,sizeof key);
 }
}
struct record_snapshot {
 unsigned char target[4096],marker[4096];
 size_t target_len,marker_len;
 struct name_list names;
};
static void snapshot_records(const char *root,struct record_snapshot *snap){
 memset(snap,0,sizeof *snap);
 read_required(root,TARGET_PATH,snap->target,sizeof snap->target,&snap->target_len);
 read_required(root,PERSIST_UPDATE_MARKER_PATH,snap->marker,sizeof snap->marker,&snap->marker_len);
 list_record_names(root,&snap->names);
}
static void expect_snapshot_unchanged(const char *root,const struct record_snapshot *snap){
 unsigned char target[4096],marker[4096];
 size_t target_len=0,marker_len=0;
 read_required(root,TARGET_PATH,target,sizeof target,&target_len);
 read_required(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker,&marker_len);
 assert(target_len==snap->target_len);
 assert(!memcmp(target,snap->target,target_len));
 assert(marker_len==snap->marker_len);
 assert(!memcmp(marker,snap->marker,marker_len));
 struct name_list now;
 list_record_names(root,&now);
 assert(now.count==snap->names.count);
 for(size_t i=0;i<now.count;i++)assert(!strcmp(now.names[i],snap->names.names[i]));
}

static void remove_tree(const char *path){
 struct stat st;
 if(lstat(path,&st)!=0)return;
 if(S_ISDIR(st.st_mode)){
  DIR *dir=opendir(path);
  if(dir){
   for(;;){
    struct dirent *entry=readdir(dir);
    if(!entry)break;
    if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;
    char child[DISK_UPDATE_IO_PATH_CAP];
    int n=snprintf(child,sizeof child,"%s/%s",path,entry->d_name);
    assert(n>0&&(size_t)n<sizeof child);
    remove_tree(child);
   }
   closedir(dir);
  }
  (void)rmdir(path);
 }else{
  (void)unlink(path);
 }
}
static void make_root(char *out,size_t cap,const char *tag){
 int n=snprintf(out,cap,"/tmp/voramnia-persist-process-%s-XXXXXX",tag);
 assert(n>0&&(size_t)n<cap);
 assert(mkdtemp(out)!=0);
}

static void dump_scenario(const char *label,const char *root,const char *summary){
 unsigned char report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,report,sizeof report,&got);
 printf("=== %s: %s ===\n",label,summary);
 printf("--- final BOOT.RPT ---\n");
 fwrite(report,1,got,stdout);
 if(!got||report[got-1]!='\n')putchar('\n');
 printf("--- end final BOOT.RPT ---\n");
 if(getenv("VORAMNIA_SHOW_SCENARIO_LOGS")){
  struct disk_update_io d;
  init_io(&d,root);
  struct log_capture capture={0};
  persist_update_boot_log_dump(&d.io,capture_emit,&capture,workspace,sizeof workspace);
  printf("=== %s final BOOT.LOG ===\n%s=== end %s ===\n",label,capture.text,label);
 }
}

static void scenario_a(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"a");
 prepare_installed(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_child("boot-apply",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=3\n"
  "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=1 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=3 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_ORPHAN_PST,new_hash,0);
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,new_hash,0);
 add_expected(log_entries,&log_count,PU_OK,new_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_record_payload(root,TARGET_PATH,new_payload,sizeof new_payload);
 assert_marker_payload(root,new_payload,sizeof new_payload);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=1 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=3 status=PU_OK\n"
  "boot=2 record=4 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,new_hash,0);
 expect_boot_log(root,log_entries,log_count);
 const enum persist_update_status statuses[]={PU_OK,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,2);
 dump_scenario("Scenario A",root,"2 process boots; step 1=PU_OK, step 2=PU_OK");
 remove_tree(root);
 puts("PASS: persistent process scenario A clean apply boot 1 PU_OK then boot 2 clean");
}

static void scenario_b(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"b");
 prepare_raw(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_killed_child("boot-apply-crash",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_NO_BACKUP\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_NO_BACKUP,zero_hash,0);
 expect_boot_log(root,log_entries,log_count);
 /* The killed child wrote and fsynced the target temp record, then died
  * inside rename before the target was replaced. */
 assert_record_payload(root,TARGET_TEMP_PATH,new_payload,sizeof new_payload);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,sizeof old_payload);
 assert_record_payload(root,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload);
 expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
 unsigned char raw_target[4096];
 size_t raw_len=0;
 read_required(root,TARGET_PATH,raw_target,sizeof raw_target,&raw_len);
 assert(raw_len==sizeof old_payload);
 assert(!memcmp(raw_target,old_payload,raw_len));
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_RESTORED_PREV\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_RESTORED_PREV\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_ORPHAN_PST,old_hash,0);
 add_expected(log_entries,&log_count,PU_SC_KEPT_PREV_IN_USE,old_hash,0);
 add_expected(log_entries,&log_count,PU_RESTORED_PREV,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,TARGET_TEMP_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,sizeof old_payload);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_RESTORED_PREV\n"
  "boot=3 record=5 status=PU_SC_REMOVED_PREV\n"
  "boot=3 record=6 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 const enum persist_update_status statuses[]={PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario B",root,"3 process boots; step 1=PU_NO_BACKUP, step 2=PU_RESTORED_PREV, step 3=PU_OK");
 remove_tree(root);
 puts("PASS: persistent process scenario B killed before rename restores PREV then clean");
}

static void scenario_c(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"c");
 prepare_installed(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_child("boot-apply-rollback-ready",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_record_payload(root,TARGET_PATH,new_payload,sizeof new_payload);
 assert_marker_payload(root,new_payload,sizeof new_payload);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,sizeof old_payload);
 assert_record_payload(root,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload);
 write_rollback_request(root,old_payload,sizeof old_payload);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_ROLLED_BACK\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_ROLLED_BACK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_ORPHAN_PST,old_hash,0);
 add_expected(log_entries,&log_count,PU_SC_KEPT_PREV_IN_USE,old_hash,0);
 add_expected(log_entries,&log_count,PU_ROLLED_BACK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_ROLLBACK_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_ROLLED_BACK\n"
  "boot=3 record=5 status=PU_SC_REMOVED_PREV\n"
  "boot=3 record=6 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 const enum persist_update_status statuses[]={PU_OK,PU_ROLLED_BACK,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario C",root,"3 process boots; step 1=PU_OK, step 2=PU_ROLLED_BACK, step 3=PU_OK");
 remove_tree(root);
 puts("PASS: persistent process scenario C rollback PU_ROLLED_BACK then clean");
}

static void scenario_d(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"d");
 prepare_installed(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_child("boot-apply",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=3\n"
  "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=1 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=3 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_ORPHAN_PST,new_hash,0);
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,new_hash,0);
 add_expected(log_entries,&log_count,PU_OK,new_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_record_payload(root,TARGET_PATH,new_payload,sizeof new_payload);
 assert_marker_payload(root,new_payload,sizeof new_payload);
 corrupt_target_one_byte(root);
 struct record_snapshot snap;
 snapshot_records(root,&snap);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target invalid)\n"
  "history=4\n"
  "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=1 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=3 status=PU_OK\n"
  "boot=2 record=4 status=PU_STATE_MISMATCH\n"
  "end\n");
 const char *detail="mismatch=APPLIED.MKR stale (target invalid)";
 add_expected(log_entries,&log_count,PU_STATE_MISMATCH,zero_hash,detail);
 expect_boot_log(root,log_entries,log_count);
 expect_snapshot_unchanged(root,&snap);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=5\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target invalid)\n"
  "history=5\n"
  "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=1 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=3 status=PU_OK\n"
  "boot=2 record=4 status=PU_STATE_MISMATCH\n"
  "boot=3 record=5 status=PU_STATE_MISMATCH\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_STATE_MISMATCH,zero_hash,detail);
 expect_boot_log(root,log_entries,log_count);
 expect_snapshot_unchanged(root,&snap);
 const enum persist_update_status statuses[]={PU_OK,PU_STATE_MISMATCH,PU_STATE_MISMATCH};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario D",root,"3 process boots; step 1=PU_OK, step 2=PU_STATE_MISMATCH, step 3=PU_STATE_MISMATCH");
 remove_tree(root);
 puts("PASS: persistent process scenario D mismatch reported unchanged twice");
}

static void case_torn_log_tail(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"t2");
 prepare_installed(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_child("boot",root);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char full[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t full_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,full,sizeof full,&full_len);
 assert(full_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char torn[2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+200u];
 memcpy(torn,full,2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 unsigned char partial[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE];
 build_log_slot(partial,3u,3u,PU_OK,old_hash,0);
 partial[199]^=0x5au;
 memcpy(torn+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,partial,200u);
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.write_file(d.io.ctx,PERSIST_UPDATE_BOOT_LOG_PATH,torn,sizeof torn));
 assert_log_file_size(root,sizeof torn);
 unsigned char check[PERSIST_UPDATE_BOOT_LOG_CAP+1024u];
 size_t check_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,check,sizeof check,&check_len);
 assert(check_len==sizeof torn);
 assert(!memcmp(check+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,PERSIST_UPDATE_BOOT_LOG_MAGIC,8));
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=3\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char rewritten[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t rewritten_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,rewritten,sizeof rewritten,&rewritten_len);
 assert(rewritten_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(!memcmp(rewritten+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,PERSIST_UPDATE_BOOT_LOG_MAGIC,8));
 assert(get_le32_bytes(rewritten+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==3u);
 dump_scenario("Case 2 torn BOOT.LOG tail",root,"3 process boots (2 setup + 1 test); final status PU_OK");
 remove_tree(root);
 puts("PASS: torn BOOT.LOG tail skipped, complete records kept, new record written over bad slot");
}

static void case_full_boot_log(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"t3");
 prepare_installed(root);
 for(unsigned i=0;i<8u;i++)spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=8\n"
  "record=8\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=8\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "boot=6 record=6 status=PU_OK\n"
  "boot=7 record=7 status=PU_OK\n"
  "boot=8 record=8 status=PU_OK\n"
  "end\n");
 struct expected_entry fill_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t fill_count=0;
 for(uint32_t seq=1;seq<=8u;seq++)add_expected_seq(fill_entries,&fill_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,fill_entries,fill_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=9\n"
  "record=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "history=8\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "boot=6 record=6 status=PU_OK\n"
  "boot=7 record=7 status=PU_OK\n"
  "boot=8 record=8 status=PU_OK\n"
  "boot=9 record=9 status=PU_OK\n"
  "end\n");
 struct expected_entry wrap_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t wrap_count=0;
 for(uint32_t seq=2;seq<=9u;seq++)add_expected_seq(wrap_entries,&wrap_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,wrap_entries,wrap_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char raw[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t raw_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,raw,sizeof raw,&raw_len);
 assert(raw_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(get_le32_bytes(raw+12)==9u);
 assert(get_le32_bytes(raw+PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==2u);
 assert(get_le32_bytes(raw+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==8u);
 dump_scenario("Case 3 full BOOT.LOG wrap",root,"9 process boots (8 fill + 1 wrap); final status PU_OK");
 remove_tree(root);
 puts("PASS: full BOOT.LOG wrapped oldest-first and kept newest 8 with consistent report");
}

static void case_torn_boot_report(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"t4");
 prepare_installed(root);
 const char fake[]="VORAMNIA BOOT REPORT\nformat=2\nboot=99\nrecord=99\nstatus=PU_BAD_CHECKSUM\n";
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.write_file(d.io.ctx,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH,
                        (const unsigned char*)fake,strlen(fake)));
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_PATH);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_PATH);
 unsigned char leftover[4096];
 size_t leftover_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH,leftover,sizeof leftover,&leftover_len);
 assert(leftover_len==strlen(fake));
 assert(!memcmp(leftover,fake,leftover_len));
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_TMP\n"
  "history=2\n"
  "boot=1 record=1 status=PU_SC_REMOVED_TMP\n"
  "boot=1 record=2 status=PU_OK\n"
  "end\n");
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 add_expected(log_entries,&log_count,PU_SC_REMOVED_TMP,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
 dump_scenario("Case 4 torn BOOT.RPT temp",root,"1 process boot; final status PU_OK");
 remove_tree(root);
 puts("PASS: leftover BOOT.RPT.TMP removed and complete BOOT.RPT written without reading temp");
}

static void case_bad_middle_log_slot(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"t5");
 prepare_installed(root);
 for(unsigned i=0;i<4u;i++)spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=4\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "end\n");
 struct expected_entry fill_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t fill_count=0;
 for(uint32_t seq=1;seq<=4u;seq++)add_expected_seq(fill_entries,&fill_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,fill_entries,fill_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char corrupt[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t corrupt_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,corrupt,sizeof corrupt,&corrupt_len);
 assert(corrupt_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char bad_magic=corrupt[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+7u]^0xffu;
 corrupt[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+7u]=bad_magic;
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.write_file(d.io.ctx,PERSIST_UPDATE_BOOT_LOG_PATH,corrupt,corrupt_len));
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=5\n"
  "record=5\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log-slot=2 skipped (bad magic)\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "end\n");
 struct expected_entry skip_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t skip_count=0;
 add_expected_seq(skip_entries,&skip_count,1u,PU_OK,old_hash,0);
 add_expected_seq(skip_entries,&skip_count,3u,PU_OK,old_hash,0);
 add_expected_seq(skip_entries,&skip_count,4u,PU_OK,old_hash,0);
 add_expected_seq(skip_entries,&skip_count,5u,PU_OK,old_hash,0);
 expect_boot_log(root,skip_entries,skip_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(after[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+7u]==bad_magic);
 dump_scenario("Case 5 bad middle BOOT.LOG slot",root,"5 process boots (4 fill + 1 test); final status PU_OK");
 remove_tree(root);
 puts("PASS: bad middle BOOT.LOG slot skipped and remaining records reported in order");
}

static void case_kill_during_temp_write(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"t6");
 prepare_raw(root);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 spawn_killed_child("boot-apply-crash-partial",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_NO_BACKUP\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_NO_BACKUP,zero_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,sizeof old_payload);
 assert_record_payload(root,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload);
 expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
 unsigned char raw_target[4096];
 size_t raw_len=0;
 read_required(root,TARGET_PATH,raw_target,sizeof raw_target,&raw_len);
 assert(raw_len==sizeof old_payload);
 assert(!memcmp(raw_target,old_payload,raw_len));
 unsigned char partial[4096];
 size_t partial_len=0;
 read_required(root,TARGET_TEMP_PATH,partial,sizeof partial,&partial_len);
 assert(partial_len==PARTIAL_TARGET_TEMP_LEN);
 unsigned char prefix[PARTIAL_TARGET_TEMP_LEN];
 build_target_record_prefix(new_payload,sizeof new_payload,prefix,sizeof prefix);
 assert(!memcmp(partial,prefix,sizeof prefix));
 size_t verify_len=0;
 struct disk_update_io d;
 init_io(&d,root);
 assert(persist_update_verify(&d.io,TARGET_TEMP_PATH,workspace,sizeof workspace,&verify_len)!=PU_OK);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_RESTORED_PREV\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_RESTORED_PREV\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_ORPHAN_PST,old_hash,0);
 add_expected(log_entries,&log_count,PU_SC_KEPT_PREV_IN_USE,old_hash,0);
 add_expected(log_entries,&log_count,PU_RESTORED_PREV,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,TARGET_TEMP_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,sizeof old_payload);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_RESTORED_PREV\n"
  "boot=3 record=5 status=PU_SC_REMOVED_PREV\n"
  "boot=3 record=6 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 const enum persist_update_status statuses[]={PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Case 6 SIGKILL during temp write",root,"3 process boots; boot 1 killed mid-write, boot 2=PU_RESTORED_PREV, boot 3=PU_OK");
 remove_tree(root);
 puts("PASS: SIGKILL after partial target temp write recovers same as Scenario B");
}

static void case_upgrade_old_staging_set(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"u1");
 prepare_installed_hand(root,1);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=8\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=8\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_RESTORED_PREV\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_ROLLED_BACK\n"
  "boot=5 status=PU_ROLLBACK_CURRENT\n"
  "boot=6 status=PU_ROLLBACK_NO_BACKUP\n"
  "boot=7 status=PU_ROLLBACK_BAD_REQUEST\n"
  "boot=8 status=PU_OK\n"
  "end\n";
 static const enum persist_update_status old_codes[8]={
  PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK,PU_ROLLED_BACK,
  PU_ROLLBACK_CURRENT,PU_ROLLBACK_NO_BACKUP,PU_ROLLBACK_BAD_REQUEST,PU_OK
 };
 unsigned char old_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(old_log,0,sizeof old_log);
 for(unsigned i=0;i<8u;i++)
  build_old_log_slot(old_log+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,i+1u,old_codes[i],old_hash);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,sizeof old_report-1u);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,old_log,sizeof old_log);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=9\n"
  "record=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "history=9\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_RESTORED_PREV\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_ROLLED_BACK\n"
  "boot=5 record=5 status=PU_ROLLBACK_CURRENT\n"
  "boot=6 record=6 status=PU_ROLLBACK_NO_BACKUP\n"
  "boot=7 record=7 status=PU_ROLLBACK_BAD_REQUEST\n"
  "boot=8 record=8 status=PU_OK\n"
  "boot=9 record=9 status=PU_OK\n"
  "end\n");
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 for(uint32_t seq=2u;seq<=8u;seq++)
  add_expected_seq(log_entries,&log_count,seq,old_codes[seq-1u],old_hash,0);
 add_expected_seq(log_entries,&log_count,9u,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,record,sizeof record);
 unsigned char new_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t new_log_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,new_log,sizeof new_log,&new_log_len);
 assert(new_log_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(!memcmp(new_log+PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                old_log+PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE));
 dump_scenario("Case 7 format=1 staging upgrade",root,"1 process boot; final status PU_OK");
 remove_tree(root);
 puts("PASS: format=1 report history kept in order, upgraded to format=2, staging records untouched");
}

static void case_legacy_report_torn_last_line(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"u2");
 prepare_installed_hand(root,1);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_RESTORED_PREV\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_O";
 static const enum persist_update_status old_codes[4]={
  PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK,PU_OK
 };
 unsigned char old_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(old_log,0,sizeof old_log);
 for(unsigned i=0;i<4u;i++)
  build_old_log_slot(old_log+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,i+1u,old_codes[i],old_hash);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,sizeof old_report-1u);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,old_log,sizeof old_log);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=5\n"
  "record=5\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_RESTORED_PREV\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "end\n");
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 for(uint32_t seq=1u;seq<=4u;seq++)
  add_expected_seq(log_entries,&log_count,seq,old_codes[seq-1u],old_hash,0);
 add_expected_seq(log_entries,&log_count,5u,PU_OK,old_hash,
  "report=format 1 truncated; kept readable history");
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,record,sizeof record);
 dump_scenario("Case 8 torn format=1 report",root,"1 process boot; final status PU_OK");
 remove_tree(root);
 puts("PASS: torn format=1 report keeps readable history, notes truncation once, writes clean format=2");
}

static void case_legacy_report_missing_history_line(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"u3");
 prepare_installed_hand(root,1);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_RESTORED_PREV\n"
  "boot=3 status=PU_OK\n"
  "end\n";
 static const enum persist_update_status old_codes[3]={
  PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK
 };
 unsigned char old_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(old_log,0,sizeof old_log);
 for(unsigned i=0;i<3u;i++)
  build_old_log_slot(old_log+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,i+1u,old_codes[i],old_hash);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,sizeof old_report-1u);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,old_log,sizeof old_log);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=4\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 record=1 status=PU_NO_BACKUP\n"
  "boot=2 record=2 status=PU_RESTORED_PREV\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "end\n");
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 for(uint32_t seq=1u;seq<=3u;seq++)
  add_expected_seq(log_entries,&log_count,seq,old_codes[seq-1u],old_hash,0);
 add_expected_seq(log_entries,&log_count,4u,PU_OK,old_hash,
  "report=format 1 truncated; kept readable history");
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,record,sizeof record);
 dump_scenario("Case 9 missing history= line",root,"1 process boot; final status PU_OK");
 remove_tree(root);
 puts("PASS: format=1 report without history= keeps readable lines, notes truncation once, writes clean format=2");
}

static void case_unknown_report_format(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"u4");
 prepare_installed_hand(root,1);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char unknown_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=7\n"
  "boot=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
  "end\n";
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,unknown_report,sizeof unknown_report-1u);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_OK\n"
  "end\n");
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH,
  (const unsigned char*)unknown_report,sizeof unknown_report-1u);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 add_expected(log_entries,&log_count,PU_OK,old_hash,
  "report=unknown format 7; preserved as BOOT.RPT.OLD");
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,record,sizeof record);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=3\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_SC_REMOVED_PREV\n"
  "boot=2 record=3 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH,
  (const unsigned char*)unknown_report,sizeof unknown_report-1u);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 dump_scenario("Case 10 unknown report format",root,"2 process boots; final status PU_OK");
 remove_tree(root);
 puts("PASS: unknown report format kept as BOOT.RPT.OLD, noted once, new format=2 report written after the copy");
}

static void case_format2_report_downgrade_guard(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"u5");
 prepare_installed_hand(root,1);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=77\n"
  "record=77\n"
  "status=PU_BAD_CHECKSUM\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_BAD_CHECKSUM\n"
  "end\n";
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,sizeof old_report-1u);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=2\n"
  "boot=1 record=1 status=PU_SC_REMOVED_PREV\n"
  "boot=1 record=2 status=PU_OK\n"
  "end\n");
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 dump_scenario("Case 11 format=2 report guard",root,"1 process boot; final status PU_OK");
 remove_tree(root);
 puts("PASS: format=2 report follows the old writer path exactly and still removes unneeded PREV");
}

static void case_report_cap_long_history(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"cap1");
 prepare_installed_hand(root,0);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=8\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=8\n"
  "boot=1 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=2 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=3 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=4 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=5 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=6 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=7 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=8 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "end\n";
 size_t old_len=sizeof old_report-1u;
 assert(old_len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 unsigned char old_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(old_log,0,sizeof old_log);
 for(unsigned i=0;i<8u;i++)
  build_old_log_slot(old_log+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,i+1u,
                     PU_ROLLBACK_BACKUP_MISMATCH,old_hash);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,old_len);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,old_log,sizeof old_log);
 spawn_child("boot",root);
 static const char after[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=9\n"
  "record=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "history=8\n"
  "boot=2 record=2 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=3 record=3 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=4 record=4 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=5 record=5 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=6 record=6 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=7 record=7 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=8 record=8 status=PU_ROLLBACK_BACKUP_MISMATCH\n"
  "boot=9 record=9 status=PU_OK\n"
  "end\n";
 assert(strlen(after)<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 expect_report(root,after);
 unsigned char raw_report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t raw_report_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,raw_report,sizeof raw_report,&raw_report_len);
 assert(raw_report_len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 assert(raw_report_len>=4u&&!memcmp(raw_report+raw_report_len-4u,"end\n",4));
 assert(raw_report_len==strlen(after));
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 for(uint32_t seq=2u;seq<=8u;seq++)
  add_expected_seq(log_entries,&log_count,seq,PU_ROLLBACK_BACKUP_MISMATCH,old_hash,0);
 add_expected_seq(log_entries,&log_count,9u,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 dump_scenario("Case 12 report cap long history",root,
  "1 process boot; 8 long old entries + own trimmed oldest first under 512 bytes");
 remove_tree(root);
 puts("PASS: report cap drops oldest long history line, keeps newest, writes valid <=512 report");
}

static void case_single_entry_shortened(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"cap2");
 prepare_installed_hand(root,0);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char old_marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(old_marker,old_payload,PAYLOAD_LEN);
 unsigned char bad_marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(bad_marker,new_payload,PAYLOAD_LEN);
 write_hand_file(root,PERSIST_UPDATE_MARKER_PATH,bad_marker,sizeof bad_marker);
 static const char before[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target hash differs)\n"
  "history=1\n"
  "boot=1 record=1 status=PU_STATE_MISMATCH\n"
  "end\n";
 assert(strlen(before)<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,before,strlen(before));
 spawn_child_entry_max("boot",root,32u);
 static const char after[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target hash differs)\n"
  "history=1\n"
  "boot=1 record=1 status=PU_ST...\n"
  "end\n";
 assert(strlen(after)<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 expect_report(root,after);
 assert(strstr(after,"status=PU_ST...\n")!=0);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 add_expected(log_entries,&log_count,PU_STATE_MISMATCH,old_hash,
  "mismatch=APPLIED.MKR stale (target hash differs)");
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 write_hand_file(root,PERSIST_UPDATE_MARKER_PATH,old_marker,sizeof old_marker);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 record=1 status=PU_STATE_MISMATCH\n"
  "boot=2 record=2 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,old_marker,sizeof old_marker);
 dump_scenario("Case 13 single entry shortened",root,
  "2 process boots; override entry budget 32; next boot parses report and reaches PU_OK");
 remove_tree(root);
 puts("PASS: over-budget single entry shortened with visible ... marker and next boot stays valid");
}

static void case_log_wrap_visible_once(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"cap3");
 prepare_installed(root);
 for(unsigned i=0;i<8u;i++)spawn_child("boot",root);
 spawn_child("boot",root);
 static const char expected[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=9\n"
  "record=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "history=8\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "boot=6 record=6 status=PU_OK\n"
  "boot=7 record=7 status=PU_OK\n"
  "boot=8 record=8 status=PU_OK\n"
  "boot=9 record=9 status=PU_OK\n"
  "end\n";
 expect_report(root,expected);
 unsigned char raw_report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t raw_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,raw_report,sizeof raw_report,&raw_len);
 assert(raw_len==strlen(expected));
 assert(raw_len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 size_t wrapped_count=0;
 for(size_t i=0;i+12u<=raw_len;i++)
  if(!memcmp(raw_report+i,"log=wrapped\n",12))wrapped_count++;
 assert(wrapped_count==1u);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 for(uint32_t seq=2u;seq<=9u;seq++)
  add_expected_seq(log_entries,&log_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char raw_log[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t raw_log_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,raw_log,sizeof raw_log,&raw_log_len);
 assert(raw_log_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(get_le32_bytes(raw_log+12)==9u);
 assert(get_le32_bytes(raw_log+PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==2u);
 assert(get_le32_bytes(raw_log+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==8u);
 dump_scenario("Case 14 log wrap visible",root,
  "9 process boots (8 fill + 1 wrap); wrapped notice once, newest slot used, history=8");
 remove_tree(root);
 puts("PASS: wrapped BOOT.LOG logs newest slot, reports log=wrapped once, history counts only trusted entries");
}

static void case_unknown_report_rotation(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"cap4");
 prepare_installed_hand(root,0);
 unsigned char record[PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN];
 build_target_record_prefix(old_payload,PAYLOAD_LEN,record,sizeof record);
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 build_marker(marker,old_payload,PAYLOAD_LEN);
 static const char first_unknown[]=
  "VORAMNIA BOOT REPORT\n"
  "format=7\n"
  "boot=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
  "end\n";
 static const char second_unknown[]=
  "VORAMNIA BOOT REPORT\n"
  "format=8\n"
  "boot=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=9 status=PU_OK\n"
  "end\n";
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,first_unknown,sizeof first_unknown-1u);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_OK\n"
  "end\n");
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH,
  (const unsigned char*)first_unknown,sizeof first_unknown-1u);
 struct expected_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=0;
 add_expected(log_entries,&log_count,PU_OK,old_hash,
  "report=unknown format 7; preserved as BOOT.RPT.OLD");
 expect_boot_log(root,log_entries,log_count);
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,second_unknown,sizeof second_unknown-1u);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "end\n");
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH,
  (const unsigned char*)second_unknown,sizeof second_unknown-1u);
 expect_file_bytes(root,"VORAMNIA/STAGING/BOOT.RPT.OLD.1",
  (const unsigned char*)first_unknown,sizeof first_unknown-1u);
 add_expected(log_entries,&log_count,PU_OK,old_hash,
  "report=unknown format 8; preserved as BOOT.RPT.OLD");
 expect_boot_log(root,log_entries,log_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=3\n"
  "record=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=3\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_OLD_PATH,
  (const unsigned char*)second_unknown,sizeof second_unknown-1u);
 expect_file_bytes(root,"VORAMNIA/STAGING/BOOT.RPT.OLD.1",
  (const unsigned char*)first_unknown,sizeof first_unknown-1u);
 expect_file_bytes(root,TARGET_PATH,record,sizeof record);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 dump_scenario("Case 15 unknown report rotation",root,
  "3 process boots; two unknown reports kept as OLD and OLD.1, next clean boot sees both as known");
 remove_tree(root);
 puts("PASS: second unknown report rotates old copy to BOOT.RPT.OLD.1 and keeps both preserved files");
}

static void case_untrusted_wrong_magic(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ut1");
 prepare_installed(root);
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 for(uint32_t seq=1u;seq<=3u;seq++)
  build_log_slot(image+(seq-1u)*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                 seq,seq,PU_OK,old_hash,0);
 unsigned char*bad_slot=image+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 build_log_slot(bad_slot,4u,4u,PU_OK,old_hash,0);
 bad_slot[0]^=0xffu;
 unsigned char bad_before[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE];
 memcpy(bad_before,bad_slot,sizeof bad_before);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=4\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log-slot=4 skipped (bad magic)\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "end\n");
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t entry_count=0;
 for(uint32_t seq=1u;seq<=4u;seq++)
  add_expected_seq(entries,&entry_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,entries,entry_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==sizeof after);
 assert(!memcmp(after+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,bad_before,sizeof bad_before));
 assert(get_le32_bytes(after+4u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==4u);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 dump_scenario("Case 16 untrusted wrong magic",root,
  "1 process boot; wrong-magic slot 4 named once and not counted as history");
 remove_tree(root);
 puts("PASS: wrong-magic slot skipped by slot number, left unchanged, and excluded from history");
}

static void case_untrusted_future_version(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ut2");
 prepare_installed(root);
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 for(uint32_t seq=1u;seq<=3u;seq++)
  build_log_slot(image+(seq-1u)*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                 seq,seq,PU_OK,old_hash,0);
 unsigned char*future_slot=image+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 build_future_log_slot(future_slot,2u,4u);
 unsigned char future_before[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE];
 memcpy(future_before,future_slot,sizeof future_before);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=4\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log-slot=4 unread (newer firmware wrote it)\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "end\n");
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t entry_count=0;
 for(uint32_t seq=1u;seq<=4u;seq++)
  add_expected_seq(entries,&entry_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,entries,entry_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==sizeof after);
 assert(!memcmp(after+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,future_before,sizeof future_before));
 assert(get_le32_bytes(after+4u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==4u);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 dump_scenario("Case 17 untrusted future version",root,
  "1 process boot; future-version slot 4 named once, kept unread, boot continues");
 remove_tree(root);
 puts("PASS: future-version slot kept unread byte-for-byte, named with newer-firmware notice, boot continues");
}

static void case_untrusted_reorder_repeat(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ut3");
 prepare_installed(root);
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 build_log_slot(image+0u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,3u,3u,PU_OK,old_hash,0);
 build_log_slot(image+1u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,1u,1u,PU_OK,old_hash,0);
 build_log_slot(image+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,2u,2u,PU_OK,old_hash,0);
 build_log_slot(image+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,2u,2u,PU_OK,old_hash,0);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=4\n"
  "record=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "log-record=2 repeated; dropped\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "end\n");
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t entry_count=0;
 for(uint32_t seq=1u;seq<=4u;seq++)
  add_expected_seq(entries,&entry_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,entries,entry_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==sizeof after);
 assert(get_le32_bytes(after+0u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==3u);
 assert(get_le32_bytes(after+1u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==1u);
 assert(get_le32_bytes(after+2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==2u);
 assert(get_le32_bytes(after+3u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==4u);
 dump_scenario("Case 18 untrusted reorder and repeat",root,
  "1 process boot; records reordered by number, repeated record 2 dropped and named once");
 remove_tree(root);
 puts("PASS: valid records reordered by record number, repeated record dropped once and named once");
}

static void case_untrusted_future_no_overwrite(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ut4");
 prepare_installed(root);
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 for(uint32_t seq=1u;seq<=7u;seq++)
  build_log_slot(image+(seq-1u)*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                 seq,seq,PU_OK,old_hash,0);
 unsigned char*future_slot=image+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
 build_future_log_slot(future_slot,2u,8u);
 unsigned char log_before[PERSIST_UPDATE_BOOT_LOG_CAP];
 memcpy(log_before,image,sizeof log_before);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=8\n"
  "record=8\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=wrapped\n"
  "log-slot=8 unread (newer firmware wrote it)\n"
  "history=7\n"
  "boot=2 record=2 status=PU_OK\n"
  "boot=3 record=3 status=PU_OK\n"
  "boot=4 record=4 status=PU_OK\n"
  "boot=5 record=5 status=PU_OK\n"
  "boot=6 record=6 status=PU_OK\n"
  "boot=7 record=7 status=PU_OK\n"
  "boot=8 record=8 status=PU_OK\n"
  "end\n");
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t entry_count=0;
 for(uint32_t seq=2u;seq<=8u;seq++)
  add_expected_seq(entries,&entry_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,entries,entry_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==sizeof after);
 assert(!memcmp(after+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                log_before+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE));
 assert(!memcmp(after+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,
                future_slot,PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE));
 assert(get_le32_bytes(after+7u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+8)==2u);
 assert(get_le32_bytes(after+0u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+12)==8u);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 dump_scenario("Case 19 future version no overwrite",root,
  "1 process boot; full log with future-version slot 8 keeps all 512 future bytes unchanged");
 remove_tree(root);
 puts("PASS: no future-version log slot overwritten; all 512 slot-8 bytes equal before and after boot");
}

static void case_untrusted_all_invalid(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ut5");
 prepare_installed(root);
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 for(uint32_t seq=1u;seq<=8u;seq++){
  unsigned char*slot=image+(seq-1u)*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
  build_log_slot(slot,seq,seq,PU_OK,old_hash,0);
  slot[28]^=0x5au;
 }
 unsigned char before[PERSIST_UPDATE_BOOT_LOG_CAP];
 memcpy(before,image,sizeof before);
 write_hand_file(root,PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "log=unreadable\n"
  "history=0\n"
  "end\n");
 expect_boot_log(root,0,0);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char after[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t after_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,after,sizeof after,&after_len);
 assert(after_len==sizeof after);
 assert(!memcmp(after,before,sizeof before));
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 dump_scenario("Case 20 untrusted all invalid",root,
  "1 process boot; every slot invalid, log unreadable once, history=0, boot still completes");
 remove_tree(root);
 puts("PASS: all-invalid log boots with unreadable said once and history=0, log bytes unchanged");
}

static void run_out_of_space_sub(const char *label,const char *tag,const char *child_cmd,
 const char *expected_path){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,tag);
 unsigned char target_record[TARGET_RECORD_LEN],prev_record[TARGET_RECORD_LEN];
 build_target_record_prefix(new_payload,PAYLOAD_LEN,target_record,sizeof target_record);
 build_target_record_prefix(old_payload,PAYLOAD_LEN,prev_record,sizeof prev_record);
 write_hand_file(root,TARGET_PATH,target_record,sizeof target_record);
 write_hand_file(root,PERSIST_UPDATE_PREV_PATH,prev_record,sizeof prev_record);
 unsigned char before_target[TARGET_RECORD_LEN],before_prev[TARGET_RECORD_LEN];
 size_t got=0;
 read_required(root,TARGET_PATH,before_target,sizeof before_target,&got);
 assert(got==sizeof before_target);
 read_required(root,PERSIST_UPDATE_PREV_PATH,before_prev,sizeof before_prev,&got);
 assert(got==sizeof before_prev);
 int rc=spawn_child_code(child_cmd,root);
 assert(rc==(int)PU_NO_SPACE);
 char expected[PERSIST_UPDATE_BOOT_REPORT_CAP+512u];
 int n=snprintf(expected,sizeof expected,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=2\n"
  "status=PU_NO_SPACE\n"
  "selfcheck=PU_SC_KEPT_PREV_UNVERIFIED\n"
  "no-space=%s\n"
  "history=2\n"
  "boot=1 record=1 status=PU_SC_KEPT_PREV_UNVERIFIED\n"
  "boot=1 record=2 status=PU_NO_SPACE\n"
  "end\n",expected_path);
 assert(n>0&&(size_t)n<sizeof expected&&(size_t)n<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 expect_report(root,expected);
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 add_expected(entries,&count,PU_SC_KEPT_PREV_UNVERIFIED,new_hash,0);
 add_expected(entries,&count,PU_NO_SPACE,new_hash,0);
 expect_boot_log(root,entries,count);
 expect_file_bytes(root,TARGET_PATH,before_target,sizeof before_target);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,before_prev,sizeof before_prev);
 expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
 expect_absent(root,TARGET_TEMP_PATH);
 dump_scenario(label,root,expected_path);
 remove_tree(root);
}

static void case_out_of_space_before_replace(void){
 run_out_of_space_sub("Case 21a out of space target write","ns1","boot-nospace-target",TARGET_PATH);
 run_out_of_space_sub("Case 21b out of space temp file","ns2","boot-nospace-temp",TARGET_TEMP_PATH);
 run_out_of_space_sub("Case 21c out of space marker","ns3","boot-nospace-marker",
  PERSIST_UPDATE_MARKER_PATH);
 puts("PASS: out of space on target/temp/marker stops before replace, names the file once, target and PREV stay byte-identical");
}

static void case_staging_read_only(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ro");
 prepare_installed(root);
 spawn_child("boot",root);
 static const char baseline_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_OK\n"
  "end\n";
 expect_report(root,baseline_report);
 struct record_snapshot snap;
 snapshot_records(root,&snap);
 unsigned char log_before[PERSIST_UPDATE_BOOT_LOG_CAP+1024u];
 size_t log_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,log_before,sizeof log_before,&log_len);
 assert(log_len==PERSIST_UPDATE_BOOT_LOG_CAP);
 unsigned char report_before[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t report_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,report_before,sizeof report_before,&report_len);
 assert(report_len==strlen(baseline_report));
 int rc=spawn_child_code("boot-readonly",root);
 assert(rc==(int)PU_STAGING_READ_ONLY);
 expect_report(root,baseline_report);
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_REPORT_PATH,report_before,report_len);
 expect_file_bytes(root,PERSIST_UPDATE_BOOT_LOG_PATH,log_before,log_len);
 expect_snapshot_unchanged(root,&snap);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
 expect_absent(root,TARGET_TEMP_PATH);
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 add_expected(entries,&count,PU_OK,old_hash,0);
 expect_boot_log(root,entries,count);
 printf("=== Case 22 read-only staging: child code=PU_STAGING_READ_ONLY; BOOT.RPT bytes unchanged ===\n");
 dump_scenario("Case 22 read-only staging",root,"1 read-only child; PU_STAGING_READ_ONLY once, no file changed");
 remove_tree(root);
 puts("PASS: read-only staging returns PU_STAGING_READ_ONLY once without modifying anything and keeps current target");
}

static void case_marker_failure_after_target(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"mk");
 prepare_installed(root);
 spawn_child("boot",root);
 static const char before_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 record=1 status=PU_OK\n"
  "end\n";
 expect_report(root,before_report);
 unsigned char new_record[TARGET_RECORD_LEN],old_record[TARGET_RECORD_LEN];
 build_target_record_prefix(new_payload,PAYLOAD_LEN,new_record,sizeof new_record);
 build_target_record_prefix(old_payload,PAYLOAD_LEN,old_record,sizeof old_record);
 write_hand_file(root,PERSIST_UPDATE_STAGING_PATH,new_record,sizeof new_record);
 int rc=spawn_child_code("apply-marker-fail",root);
 assert(rc==(int)PU_SHORT_WRITE);
 expect_file_bytes(root,TARGET_PATH,new_record,sizeof new_record);
 assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,PAYLOAD_LEN);
 expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
 expect_report(root,before_report);
 spawn_child("boot",root);
 static const char after_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=2\n"
  "record=4\n"
  "status=PU_RESTORED_PREV\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 record=1 status=PU_OK\n"
  "boot=2 record=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 record=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=2 record=4 status=PU_RESTORED_PREV\n"
  "end\n";
 expect_report(root,after_report);
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 add_expected(entries,&count,PU_OK,old_hash,0);
 add_expected(entries,&count,PU_SC_REMOVED_ORPHAN_PST,old_hash,0);
 add_expected(entries,&count,PU_SC_KEPT_PREV_IN_USE,old_hash,0);
 add_expected(entries,&count,PU_RESTORED_PREV,old_hash,0);
 expect_boot_log(root,entries,count);
 expect_file_bytes(root,TARGET_PATH,old_record,sizeof old_record);
 assert_marker_payload(root,old_payload,PAYLOAD_LEN);
 expect_file_bytes(root,PERSIST_UPDATE_PREV_PATH,old_record,sizeof old_record);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 expect_absent(root,TARGET_TEMP_PATH);
 dump_scenario("Case 23 marker failure after good target",root,
  "forced apply marker failure -> next boot restores PREV with PU_RESTORED_PREV");
 remove_tree(root);
 puts("PASS: forced marker failure after target rename restores PREV and reports PU_RESTORED_PREV");
}

static void run_report_failure_case(const char *label,const char *tag,const char *child_cmd){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,tag);
 unsigned char target_record[TARGET_RECORD_LEN],marker[PERSIST_UPDATE_MARKER_SIZE];
 build_target_record_prefix(new_payload,PAYLOAD_LEN,target_record,sizeof target_record);
 build_marker(marker,new_payload,PAYLOAD_LEN);
 write_hand_file(root,TARGET_PATH,target_record,sizeof target_record);
 write_hand_file(root,PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
 static const char old_report[]=
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=7\n"
  "record=7\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=0\n"
  "end\n";
 write_hand_file(root,PERSIST_UPDATE_BOOT_REPORT_PATH,old_report,sizeof old_report-1u);
 unsigned char before_target[TARGET_RECORD_LEN],before_marker[PERSIST_UPDATE_MARKER_SIZE];
 size_t got=0;
 read_required(root,TARGET_PATH,before_target,sizeof before_target,&got);
 assert(got==sizeof before_target);
 read_required(root,PERSIST_UPDATE_MARKER_PATH,before_marker,sizeof before_marker,&got);
 assert(got==sizeof before_marker);
 int rc=spawn_child_code(child_cmd,root);
 assert(rc==(int)PU_OK);
 expect_report(root,old_report);
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 add_expected(entries,&count,PU_OK,new_hash,"report=BOOT.RPT write failed");
 expect_boot_log(root,entries,count);
 expect_file_bytes(root,TARGET_PATH,before_target,sizeof before_target);
 expect_file_bytes(root,PERSIST_UPDATE_MARKER_PATH,before_marker,sizeof before_marker);
 assert_record_payload(root,TARGET_PATH,new_payload,PAYLOAD_LEN);
 assert_marker_payload(root,new_payload,PAYLOAD_LEN);
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 dump_scenario(label,root,"BOOT.RPT unchanged; BOOT.LOG records report failure; applied target and marker intact");
 remove_tree(root);
}

static void case_report_write_failure(void){
 run_report_failure_case("Case 24 report write failure","rw","boot-report-write-fail");
 puts("PASS: report write failure keeps old BOOT.RPT, logs report failure, applied target and marker intact");
}

static void case_report_rename_failure(void){
 run_report_failure_case("Case 25 report rename failure","rr","boot-report-rename-fail");
 puts("PASS: report rename failure removes temp, keeps old BOOT.RPT, logs report failure, applied target intact");
}

struct tree_file { char path[512]; unsigned char *data; size_t len; };
struct tree_snapshot { struct tree_file *files; size_t count,cap; };
static void tree_snapshot_add(struct tree_snapshot *s,const char *path,
 const unsigned char *data,size_t len){
 if(s->count==s->cap){
  s->cap=s->cap?s->cap*2u:32u;
  s->files=realloc(s->files,s->cap*sizeof *s->files);
  assert(s->files);
 }
 assert(strlen(path)<sizeof s->files[0].path);
 strcpy(s->files[s->count].path,path);
 s->files[s->count].len=len;
 s->files[s->count].data=malloc(len?len:1u);
 assert(s->files[s->count].data);
 if(len)memcpy(s->files[s->count].data,data,len);
 s->count++;
}
static void tree_collect(const char *root,const char *rel,struct tree_snapshot *s){
 char dir[DISK_UPDATE_IO_PATH_CAP];
 int n=snprintf(dir,sizeof dir,"%s%s%s",root,*rel?"/":"",rel);
 assert(n>0&&(size_t)n<sizeof dir);
 DIR *d=opendir(dir);
 assert(d);
 for(;;){
  errno=0;
  struct dirent *e=readdir(d);
  if(!e){assert(!errno);break;}
  if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
  char child[512];
  n=snprintf(child,sizeof child,"%s%s%s",rel,*rel?"/":"",e->d_name);
  assert(n>0&&(size_t)n<sizeof child);
  char full[DISK_UPDATE_IO_PATH_CAP];
  n=snprintf(full,sizeof full,"%s/%s",root,child);
  assert(n>0&&(size_t)n<sizeof full);
  struct stat st;
  assert(lstat(full,&st)==0);
  if(S_ISDIR(st.st_mode)){
   tree_collect(root,child,s);
  }else if(S_ISREG(st.st_mode)){
   FILE *f=fopen(full,"rb");
   assert(f);
   assert(st.st_size>=0);
   size_t len=(size_t)st.st_size;
   unsigned char *buf=malloc(len?len:1u);
   assert(buf);
   if(len)assert(fread(buf,1,len,f)==len);
   assert(fclose(f)==0);
   tree_snapshot_add(s,child,buf,len);
   free(buf);
  }else assert(0);
 }
 closedir(d);
}
static int tree_file_cmp(const void *a,const void *b){
 const struct tree_file *fa=a,*fb=b;
 return strcmp(fa->path,fb->path);
}
static void tree_snapshot_take(const char *root,struct tree_snapshot *s){
 memset(s,0,sizeof *s);
 tree_collect(root,"",s);
 qsort(s->files,s->count,sizeof s->files[0],tree_file_cmp);
}
static int tree_snapshot_has(const struct tree_snapshot *s,const char *path){
 for(size_t i=0;i<s->count;i++)if(!strcmp(s->files[i].path,path))return 1;
 return 0;
}
static void tree_snapshot_assert_unchanged(const char *root,const struct tree_snapshot *before){
 struct tree_snapshot after;
 tree_snapshot_take(root,&after);
 assert(after.count==before->count);
 for(size_t i=0;i<before->count;i++){
  assert(!strcmp(after.files[i].path,before->files[i].path));
  assert(after.files[i].len==before->files[i].len);
  assert(before->files[i].len==0||!memcmp(after.files[i].data,before->files[i].data,before->files[i].len));
 }
 for(size_t i=0;i<after.count;i++)free(after.files[i].data);
 free(after.files);
}
static void tree_snapshot_free(struct tree_snapshot *s){
 for(size_t i=0;i<s->count;i++)free(s->files[i].data);
 free(s->files);
 memset(s,0,sizeof *s);
}
static int spawn_child_capture_args(char *const args[],char *out,size_t cap){
 assert(out&&cap);
 fflush(stdout);
 fflush(stderr);
 int fds[2];
 assert(pipe(fds)==0);
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  close(fds[0]);
  assert(dup2(fds[1],STDOUT_FILENO)>=0);
  close(fds[1]);
  execv(self_exe,args);
  _exit(127);
 }
 close(fds[1]);
 size_t len=0;
 out[0]=0;
 for(;;){
  char buf[256];
  ssize_t n=read(fds[0],buf,sizeof buf);
  if(n<0){if(errno==EINTR)continue;assert(0);}
  if(!n)break;
  assert(len+(size_t)n+1<cap);
  memcpy(out+len,buf,(size_t)n);
  len+=(size_t)n;
  out[len]=0;
 }
 close(fds[0]);
 int status=0;
 while(waitpid(pid,&status,0)<0){if(errno!=EINTR)assert(0);}
 assert(WIFEXITED(status));
 return WEXITSTATUS(status);
}
static void dry_run_prepare_logged(const char *root,int with_package,int corrupt_package){
 prepare_installed(root);
 spawn_child("boot",root);
 if(with_package){
  struct disk_update_io d;
  init_io(&d,root);
  assert(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                              workspace,sizeof workspace)==PU_OK);
  if(corrupt_package){
   unsigned char buf[TARGET_RECORD_LEN];
   size_t got=0;
   read_required(root,PERSIST_UPDATE_STAGING_PATH,buf,sizeof buf,&got);
   assert(got==sizeof buf);
   buf[PERSIST_UPDATE_HEADER_SIZE+10u]^=0x55u;
   write_hand_file(root,PERSIST_UPDATE_STAGING_PATH,buf,sizeof buf);
  }
 }
}
static void case_unexpected_file_named(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"ue");
 prepare_installed(root);
 static const char extra[]="extra\n";
 write_hand_file(root,"VORAMNIA/STAGING/EXTRA.TXT",extra,sizeof extra-1u);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=2\n"
  "boot=1\n"
  "record=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_UNEXPECTED_FILE\n"
  "unexpected=EXTRA.TXT\n"
  "history=2\n"
  "boot=1 record=1 status=PU_SC_UNEXPECTED_FILE\n"
  "boot=1 record=2 status=PU_OK\n"
  "end\n");
 struct expected_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=0;
 add_expected(entries,&count,PU_SC_UNEXPECTED_FILE,old_hash,"unexpected=EXTRA.TXT");
 add_expected(entries,&count,PU_OK,old_hash,0);
 expect_boot_log(root,entries,count);
 expect_file_bytes(root,"VORAMNIA/STAGING/EXTRA.TXT",(const unsigned char*)extra,sizeof extra-1u);
 dump_scenario("Case 26 unexpected file naming",root,
  "self-check names EXTRA.TXT in BOOT.RPT and BOOT.LOG");
 remove_tree(root);
 puts("PASS: self-check names unexpected staging file in BOOT.RPT and BOOT.LOG and leaves it alone");
}

static const char dry_run_expected_good[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: OK\n"
 "step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n"
 "step 3 verify target record: OK\n"
 "step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: OK\n"
 "step 5 check backup space: OK\n"
 "step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: OK\n"
 "step 7 check staging consistency: OK\n"
 "step 8 check target temp and marker space: OK\n"
 "step 9 would delete leftover target temp VORAMNIA/INCOMING/BOOTX64.EFI.TMP if present: NOT DONE (dry run)\n"
 "step 10 would write backup VORAMNIA/STAGING/PREV.BIN: NOT DONE (dry run)\n"
 "step 11 would write target temp VORAMNIA/INCOMING/BOOTX64.EFI.TMP: NOT DONE (dry run)\n"
 "step 12 would rename VORAMNIA/INCOMING/BOOTX64.EFI.TMP to VORAMNIA/INCOMING/BOOTX64.EFI: NOT DONE (dry run)\n"
 "step 13 would verify target VORAMNIA/INCOMING/BOOTX64.EFI: NOT DONE (dry run)\n"
 "step 14 would write marker VORAMNIA/STAGING/APPLIED.MKR: NOT DONE (dry run)\n"
 "result: READY (no files changed)\n";
static const char dry_run_expected_missing[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: OK\n"
 "step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n"
 "step 3 verify target record: OK\n"
 "step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: OK\n"
 "step 5 check backup space: OK\n"
 "step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: FAILED PU_NOT_STAGED\n"
 "blocker=missing package\n"
 "result: BLOCKED (no files changed)\n";
static const char dry_run_expected_bad_hash[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: OK\n"
 "step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n"
 "step 3 verify target record: OK\n"
 "step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: OK\n"
 "step 5 check backup space: OK\n"
 "step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: FAILED PU_BAD_CHECKSUM\n"
 "blocker=bad package hash\n"
 "result: BLOCKED (no files changed)\n";
static const char dry_run_expected_backup[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: OK\n"
 "step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n"
 "step 3 verify target record: OK\n"
 "step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: FAILED PU_SHORT_WRITE\n"
 "blocker=backup not writable\n"
 "result: BLOCKED (no files changed)\n";
static const char dry_run_expected_nospace[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: OK\n"
 "step 2 read target VORAMNIA/INCOMING/BOOTX64.EFI: OK\n"
 "step 3 verify target record: OK\n"
 "step 4 check backup VORAMNIA/STAGING/PREV.BIN writable: OK\n"
 "step 5 check backup space: OK\n"
 "step 6 verify staged record VORAMNIA/STAGING/BOOTX64.EFI.PST: OK\n"
 "step 7 check staging consistency: OK\n"
 "step 8 check target temp and marker space: FAILED PU_NO_SPACE\n"
 "blocker=not enough space\n"
 "result: BLOCKED (no files changed)\n";
static const char dry_run_expected_readonly[]=
 "VORAMNIA PERSISTENT UPDATE DRY RUN\n"
 "read-only: no file write, rename, or delete is performed\n"
 "step 1 check staging writable: FAILED PU_STAGING_READ_ONLY\n"
 "blocker=staging read-only\n"
 "result: BLOCKED (no files changed)\n";
static int run_dry_run_capture(const char *arg1,const char *root,char *out,size_t cap){
 char *args[]={self_exe,(char*)arg1,(char*)root,0};
 return spawn_child_capture_args(args,out,cap);
}
static void dry_run_assert_tree_has_logs(const struct tree_snapshot *snap){
 assert(tree_snapshot_has(snap,PERSIST_UPDATE_BOOT_LOG_PATH));
 assert(tree_snapshot_has(snap,PERSIST_UPDATE_BOOT_REPORT_PATH));
}
static void case_dry_run_good(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"dr1");
 dry_run_prepare_logged(root,1,0);
 struct tree_snapshot snap;
 tree_snapshot_take(root,&snap);
 dry_run_assert_tree_has_logs(&snap);
 char out[4096];
 int rc=run_dry_run_capture("--dry-run",root,out,sizeof out);
 assert(rc==0);
 assert(!strcmp(out,dry_run_expected_good));
 tree_snapshot_assert_unchanged(root,&snap);
 tree_snapshot_free(&snap);
 remove_tree(root);
 puts("PASS: dry-run good set prints every step in order and leaves every file byte-identical including BOOT.LOG and BOOT.RPT");
}
static void dry_run_blocker_case(const char *tag,const char *arg1,int with_package,
 int corrupt_package,const char *expected,int expected_rc,const char *pass_line){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,tag);
 dry_run_prepare_logged(root,with_package,corrupt_package);
 struct tree_snapshot snap;
 tree_snapshot_take(root,&snap);
 dry_run_assert_tree_has_logs(&snap);
 char out[4096];
 int rc=run_dry_run_capture(arg1,root,out,sizeof out);
 assert(rc==expected_rc);
 assert(!strcmp(out,expected));
 tree_snapshot_assert_unchanged(root,&snap);
 tree_snapshot_free(&snap);
 remove_tree(root);
 puts(pass_line);
}
static void case_dry_run_blockers(void){
 dry_run_blocker_case("dr2","--dry-run",0,0,dry_run_expected_missing,1,
  "PASS: dry-run names missing package and leaves every file byte-identical");
 dry_run_blocker_case("dr3","--dry-run",1,1,dry_run_expected_bad_hash,1,
  "PASS: dry-run names bad package hash and leaves every file byte-identical");
 dry_run_blocker_case("dr4","dry-run-backup-fail",1,0,dry_run_expected_backup,(int)PU_SHORT_WRITE,
  "PASS: dry-run names backup not writable and leaves every file byte-identical");
 dry_run_blocker_case("dr5","dry-run-nospace",1,0,dry_run_expected_nospace,(int)PU_NO_SPACE,
  "PASS: dry-run names not enough space and leaves every file byte-identical");
 dry_run_blocker_case("dr6","dry-run-readonly",1,0,dry_run_expected_readonly,(int)PU_STAGING_READ_ONLY,
  "PASS: dry-run names staging read-only and leaves every file byte-identical");
}
static void case_dry_run_twice(void){
 char root[DISK_UPDATE_IO_PATH_CAP];
 make_root(root,sizeof root,"dr7");
 dry_run_prepare_logged(root,1,0);
 struct tree_snapshot snap;
 tree_snapshot_take(root,&snap);
 dry_run_assert_tree_has_logs(&snap);
 char out1[4096],out2[4096];
 int rc1=run_dry_run_capture("--dry-run",root,out1,sizeof out1);
 assert(rc1==0);
 assert(!strcmp(out1,dry_run_expected_good));
 tree_snapshot_assert_unchanged(root,&snap);
 int rc2=run_dry_run_capture("--dry-run",root,out2,sizeof out2);
 assert(rc2==0);
 assert(!strcmp(out2,dry_run_expected_good));
 assert(!strcmp(out1,out2));
 tree_snapshot_assert_unchanged(root,&snap);
 tree_snapshot_free(&snap);
 remove_tree(root);
 puts("PASS: dry-run twice prints the same output and leaves every file byte-identical after each run including BOOT.LOG and BOOT.RPT");
}

#define FUZZ_RUN_COUNT 40u
enum fuzz_kill_point {
 FUZZ_KILL_BEFORE_TEMP=0,
 FUZZ_KILL_PARTIAL_TEMP,
 FUZZ_KILL_AFTER_WRITE_BEFORE_FSYNC,
 FUZZ_KILL_AFTER_FSYNC_BEFORE_RENAME,
 FUZZ_KILL_AFTER_RENAME,
 FUZZ_KILL_AFTER_REPORT,
 FUZZ_KILL_POINT_COUNT
};
static const char *const fuzz_kill_names[FUZZ_KILL_POINT_COUNT]={
 "before-temp-file",
 "partway-temp-write",
 "after-write-before-fsync",
 "after-fsync-before-rename",
 "after-rename",
 "after-report-written"
};
/* Fixed seed list for the crash fuzz. The kill point and partial write size
 * are derived from each seed with the same deterministic xorshift32 routine,
 * so every run repeats exactly. */
static const uint32_t fuzz_seed_list[FUZZ_RUN_COUNT]={
 101u,103u,107u,109u,113u,127u,131u,137u,139u,149u,
 151u,157u,163u,167u,173u,179u,181u,191u,193u,197u,
 199u,211u,223u,227u,229u,233u,239u,241u,251u,257u,
 263u,269u,271u,277u,281u,283u,293u,307u,311u,313u
};
struct fuzz_plan { uint32_t seed; unsigned point; size_t partial_bytes; };
static uint32_t fuzz_next_random(uint32_t *state){
 uint32_t x=*state;
 x^=x<<13; x^=x>>17; x^=x<<5;
 *state=x;
 return x;
}
static struct fuzz_plan fuzz_plan_for(uint32_t seed){
 struct fuzz_plan plan;
 uint32_t rng=seed;
 plan.seed=seed;
 plan.point=fuzz_next_random(&rng)%(uint32_t)FUZZ_KILL_POINT_COUNT;
 plan.partial_bytes=1u+(size_t)(fuzz_next_random(&rng)%(uint32_t)(TARGET_RECORD_LEN-1u));
 return plan;
}
static int fuzz_seed_known(uint32_t seed){
 for(size_t i=0;i<FUZZ_RUN_COUNT;i++)if(fuzz_seed_list[i]==seed)return 1;
 return 0;
}
static void fuzz_abort(uint32_t seed,const char *point,const char *what){
 fprintf(stderr,"FUZZ FAIL seed=%u kill=%s invariant=%s\n",seed,point,what);
 fflush(stderr);
 abort();
}
static void fuzz_require(int ok,uint32_t seed,const char *point,const char *what){
 if(!ok)fuzz_abort(seed,point,what);
}
struct all_name_list { char names[16][64]; size_t count; };
static void collect_all_name(void *ctx,const char *name){
 struct all_name_list *list=ctx;
 assert(name&&*name);
 size_t n=strlen(name);
 assert(n<64);
 assert(list->count<16);
 memcpy(list->names[list->count],name,n+1);
 list->count++;
}
static void list_all_names(const char *root,const char *rel,struct all_name_list *out){
 memset(out,0,sizeof *out);
 struct disk_update_io d;
 init_io(&d,root);
 assert(d.io.list_dir(d.io.ctx,rel,collect_all_name,out));
 for(size_t i=1;i<out->count;i++){
  char key[64];
  memcpy(key,out->names[i],sizeof key);
  size_t j=i;
  while(j>0&&strcmp(out->names[j-1],key)>0){
   memcpy(out->names[j],out->names[j-1],sizeof out->names[j]);
   j--;
  }
  memcpy(out->names[j],key,sizeof key);
 }
}
static void expect_dir_names(const char *root,const char *rel,
 const char *const *expected,size_t expected_count){
 struct all_name_list names;
 list_all_names(root,rel,&names);
 assert(names.count==expected_count);
 for(size_t i=0;i<expected_count;i++)assert(!strcmp(names.names[i],expected[i]));
}
static int read_optional(const char *root,const char *rel,unsigned char *buf,size_t cap,size_t *got){
 struct disk_update_io d;
 init_io(&d,root);
 *got=0;
 int r=d.io.read_file(d.io.ctx,rel,buf,cap,got);
 assert(r==0||r==1);
 return r==1;
}
static void expect_raw_target(const char *root){
 unsigned char buf[1024];
 size_t got=0;
 read_required(root,TARGET_PATH,buf,sizeof buf,&got);
 assert(got==PAYLOAD_LEN);
 assert(!memcmp(buf,old_payload,PAYLOAD_LEN));
}
static void expect_target_version(const char *root,const unsigned char *payload,uint32_t version){
 unsigned char buf[1024];
 size_t got=0;
 read_required(root,TARGET_PATH,buf,sizeof buf,&got);
 assert(got==TARGET_RECORD_LEN);
 assert(!memcmp(buf,PERSIST_UPDATE_MAGIC,8));
 assert(get_le32_bytes(buf+8)==version);
 assert(get_le32_bytes(buf+12)==PAYLOAD_LEN);
 unsigned char digest[32];
 update_sha256(payload,PAYLOAD_LEN,digest);
 assert(!memcmp(buf+16,digest,32));
 assert(!memcmp(buf+PERSIST_UPDATE_HEADER_SIZE,payload,PAYLOAD_LEN));
}
static void append_text(char *out,size_t cap,size_t *pos,const char *text){
 size_t n=strlen(text);
 assert(*pos+n<cap);
 memcpy(out+*pos,text,n);
 *pos+=n;
 out[*pos]=0;
}
static void append_line(char *out,size_t cap,size_t *pos,const char *fmt,...){
 char line[256];
 va_list ap;
 va_start(ap,fmt);
 int n=vsnprintf(line,sizeof line,fmt,ap);
 va_end(ap);
 assert(n>0&&(size_t)n<sizeof line);
 append_text(out,cap,pos,line);
}
static size_t fuzz_validate_log(const char *root,uint32_t seed,const char *point,
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS]){
 unsigned char raw[PERSIST_UPDATE_BOOT_LOG_CAP];
 size_t raw_len=0;
 read_required(root,PERSIST_UPDATE_BOOT_LOG_PATH,raw,sizeof raw,&raw_len);
 fuzz_require(raw_len==PERSIST_UPDATE_BOOT_LOG_CAP,seed,point,"BOOT.LOG is 4096 complete bytes");
 struct disk_update_io d;
 init_io(&d,root);
 size_t count=persist_update_boot_log_read(&d.io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                           workspace,sizeof workspace);
 fuzz_require(count>0&&count<=PERSIST_UPDATE_BOOT_LOG_SLOTS,seed,point,"BOOT.LOG has complete records");
 size_t observed=0;
 int zero_seen=0;
 for(size_t i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS;i++){
  const unsigned char *slot=raw+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
  int all_zero=1;
  for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;j++)if(slot[j]){all_zero=0;break;}
  if(all_zero){zero_seen=1;continue;}
  fuzz_require(!zero_seen,seed,point,"BOOT.LOG slots are packed with no gap");
  fuzz_require(!memcmp(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8),seed,point,"BOOT.LOG slot magic is complete");
  fuzz_require(get_le32_bytes(slot+8)==PERSIST_UPDATE_BOOT_LOG_VERSION,seed,point,"BOOT.LOG slot version is valid");
  uint32_t seq=get_le32_bytes(slot+12);
  uint32_t code=get_le32_bytes(slot+16);
  uint32_t step=get_le32_bytes(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET);
  fuzz_require(seq==observed+1u,seed,point,"BOOT.LOG sequences are in order");
  fuzz_require(code<=(uint32_t)PU_STATE_MISMATCH,seed,point,"BOOT.LOG code is valid");
  fuzz_require(step>=1u,seed,point,"BOOT.LOG record has a process boot step");
  uint32_t h=2166136261u;
  for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;j++){
   unsigned char b=(j>=28u&&j<32u)?0:slot[j];
   h^=b;h*=16777619u;
  }
  fuzz_require(h==get_le32_bytes(slot+28),seed,point,"BOOT.LOG slot checksum is complete");
  for(size_t j=PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET+4u;j<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;j++)
   fuzz_require(slot[j]==0,seed,point,"BOOT.LOG slot padding is complete");
  struct persist_update_boot_entry e=entries[observed];
  fuzz_require(e.sequence==seq&&e.boot_step==step&&(uint32_t)e.code==code,seed,point,"BOOT.LOG decoded entry matches raw slot");
  fuzz_require(!memcmp(e.payload_hash,slot+20,8),seed,point,"BOOT.LOG decoded hash matches raw slot");
  observed++;
 }
 fuzz_require(observed==count,seed,point,"BOOT.LOG holds only complete records in order");
 uint32_t completed=0;
 for(size_t i=0;i<count;i++){
  if(is_selfcheck_event(entries[i].code)){
   fuzz_require(entries[i].boot_step==completed+1u,seed,point,"self-check record has its process boot step");
  }else{
   completed++;
   fuzz_require(entries[i].boot_step==completed,seed,point,"boot status record advances the process boot step");
  }
 }
 return count;
}
static void fuzz_expect_report(const char *root,uint32_t seed,const char *point,
 const struct persist_update_boot_entry *entries,size_t count,
 enum persist_update_status status,enum persist_update_status selfcheck){
 fuzz_require(count>0,seed,point,"report has a log history");
 fuzz_require(entries[count-1].code==status,seed,point,"latest log record matches report status");
 char expected[2048];
 size_t pos=0;
 append_text(expected,sizeof expected,&pos,"VORAMNIA BOOT REPORT\n");
 append_text(expected,sizeof expected,&pos,"format=2\n");
 append_line(expected,sizeof expected,&pos,"boot=%u\n",entries[count-1].boot_step);
 append_line(expected,sizeof expected,&pos,"record=%u\n",entries[count-1].sequence);
 append_line(expected,sizeof expected,&pos,"status=%s\n",persist_update_status_code_name(status));
 append_line(expected,sizeof expected,&pos,"selfcheck=%s\n",persist_update_status_code_name(selfcheck));
 append_line(expected,sizeof expected,&pos,"history=%zu\n",count);
 for(size_t i=0;i<count;i++){
  append_line(expected,sizeof expected,&pos,"boot=%u record=%u status=%s\n",
              entries[i].boot_step,entries[i].sequence,
              persist_update_status_code_name(entries[i].code));
 }
 append_text(expected,sizeof expected,&pos,"end\n");
 fuzz_require(pos<=PERSIST_UPDATE_BOOT_REPORT_CAP,seed,point,"report fits its size cap");
 unsigned char actual[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,actual,sizeof actual,&got);
 fuzz_require(got==pos&&!memcmp(actual,expected,pos),seed,point,"BOOT.RPT is complete and matches BOOT.LOG");
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
}
static const char *const fuzz_apply_names[]={"BOOT.LOG","BOOT.RPT","BOOTX64.EFI.PST","PREV.BIN"};
static const char *const fuzz_recovery_names[]={"APPLIED.MKR","BOOT.LOG","BOOT.RPT","PREV.BIN"};
static const char *const fuzz_final_names[]={"APPLIED.MKR","BOOT.LOG","BOOT.RPT"};
static const char *const fuzz_incoming_clean[]={"BOOTX64.EFI"};
static const char *const fuzz_incoming_temp[]={"BOOTX64.EFI","BOOTX64.EFI.TMP"};
static void fuzz_expect_applied_clean(const char *root){
 expect_dir_names(root,PERSIST_UPDATE_STAGING_DIR,fuzz_final_names,3);
 expect_dir_names(root,"VORAMNIA/INCOMING",fuzz_incoming_clean,1);
 expect_target_version(root,new_payload,2);
 assert_marker_payload(root,new_payload,PAYLOAD_LEN);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 expect_absent(root,TARGET_TEMP_PATH);
}
static void fuzz_check_contents(const char *root,uint32_t seed,const char *point,
 const struct fuzz_plan *plan,int phase){
 expect_absent(root,PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH);
 expect_absent(root,PERSIST_UPDATE_BOOT_LOG_TEMP_PATH);
 if(plan->point==FUZZ_KILL_AFTER_REPORT){
  fuzz_expect_applied_clean(root);
  return;
 }
 if(phase==0){
  expect_dir_names(root,PERSIST_UPDATE_STAGING_DIR,fuzz_apply_names,4);
  int has_temp=plan->point==FUZZ_KILL_PARTIAL_TEMP||
   plan->point==FUZZ_KILL_AFTER_WRITE_BEFORE_FSYNC||
   plan->point==FUZZ_KILL_AFTER_FSYNC_BEFORE_RENAME;
  expect_dir_names(root,"VORAMNIA/INCOMING",has_temp?fuzz_incoming_temp:fuzz_incoming_clean,
                   has_temp?2u:1u);
  assert_record_payload(root,PERSIST_UPDATE_STAGING_PATH,new_payload,PAYLOAD_LEN);
  assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,PAYLOAD_LEN);
  expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
  if(plan->point==FUZZ_KILL_AFTER_RENAME){
   expect_absent(root,TARGET_TEMP_PATH);
   expect_target_version(root,new_payload,2);
  }else{
   expect_raw_target(root);
   unsigned char full[TARGET_RECORD_LEN];
   build_target_record_prefix(new_payload,PAYLOAD_LEN,full,sizeof full);
   if(plan->point==FUZZ_KILL_BEFORE_TEMP){
    expect_absent(root,TARGET_TEMP_PATH);
   }else if(plan->point==FUZZ_KILL_PARTIAL_TEMP){
    unsigned char buf[TARGET_RECORD_LEN];
    size_t got=0;
    assert(read_optional(root,TARGET_TEMP_PATH,buf,sizeof buf,&got));
    fuzz_require(plan->partial_bytes>0&&plan->partial_bytes<TARGET_RECORD_LEN,seed,point,"partial temp length is partial");
    fuzz_require(got==plan->partial_bytes&&!memcmp(buf,full,got),seed,point,"partial temp is an exact record prefix");
    struct disk_update_io d;
    init_io(&d,root);
    size_t verify_len=0;
    fuzz_require(persist_update_verify(&d.io,TARGET_TEMP_PATH,workspace,sizeof workspace,&verify_len)!=PU_OK,
                 seed,point,"partial temp never verifies as a real record");
   }else{
    unsigned char buf[TARGET_RECORD_LEN];
    size_t got=0;
    assert(read_optional(root,TARGET_TEMP_PATH,buf,sizeof buf,&got));
    fuzz_require(got==TARGET_RECORD_LEN&&!memcmp(buf,full,sizeof full),seed,point,"complete temp is the full new record");
    struct disk_update_io d;
    init_io(&d,root);
    size_t verify_len=0;
    fuzz_require(persist_update_verify(&d.io,TARGET_TEMP_PATH,workspace,sizeof workspace,&verify_len)==PU_OK&&
                 verify_len==PAYLOAD_LEN,seed,point,"complete temp verifies as the new record");
   }
  }
  return;
 }
 if(phase==1){
  expect_dir_names(root,PERSIST_UPDATE_STAGING_DIR,fuzz_recovery_names,4);
  expect_dir_names(root,"VORAMNIA/INCOMING",fuzz_incoming_clean,1);
  expect_target_version(root,old_payload,2);
  assert_marker_payload(root,old_payload,PAYLOAD_LEN);
  assert_record_payload(root,PERSIST_UPDATE_PREV_PATH,old_payload,PAYLOAD_LEN);
  expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
  expect_absent(root,TARGET_TEMP_PATH);
  return;
 }
 expect_dir_names(root,PERSIST_UPDATE_STAGING_DIR,fuzz_final_names,3);
 expect_dir_names(root,"VORAMNIA/INCOMING",fuzz_incoming_clean,1);
 expect_target_version(root,old_payload,2);
 assert_marker_payload(root,old_payload,PAYLOAD_LEN);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 expect_absent(root,PERSIST_UPDATE_STAGING_PATH);
 expect_absent(root,TARGET_TEMP_PATH);
}
static int target_record_matches(const char *root,const unsigned char *payload,unsigned char out_hash[32]){
 struct disk_update_io d;
 init_io(&d,root);
 size_t verified=0;
 if(persist_update_verify(&d.io,TARGET_PATH,workspace,sizeof workspace,&verified)!=PU_OK)return 0;
 if(verified!=PAYLOAD_LEN)return 0;
 if(get_le32_bytes(workspace+8)!=PERSIST_UPDATE_VERSION)return 0;
 update_sha256(payload,PAYLOAD_LEN,out_hash);
 return !memcmp(workspace+16,out_hash,32);
}
static int marker_record_matches(const char *root,const unsigned char hash[32]){
 unsigned char buf[PERSIST_UPDATE_MARKER_SIZE];
 size_t got=0;
 if(!read_optional(root,PERSIST_UPDATE_MARKER_PATH,buf,sizeof buf,&got))return 0;
 if(got!=PERSIST_UPDATE_MARKER_SIZE)return 0;
 if(memcmp(buf,PERSIST_UPDATE_MARKER_MAGIC,8))return 0;
 if(get_le32_bytes(buf+8)!=PERSIST_UPDATE_MARKER_VERSION)return 0;
 return !memcmp(buf+12,hash,32);
}
static void fuzz_check_applied_invariant(const char *root,uint32_t seed,const char *point,
 const struct persist_update_boot_entry *entries,size_t count){
 unsigned char new_digest[32];
 update_sha256(new_payload,PAYLOAD_LEN,new_digest);
 int log_applied=0;
 for(size_t i=0;i<count;i++){
  if(entries[i].code==PU_OK&&!memcmp(entries[i].payload_hash,new_digest,8))
   log_applied=1;
 }
 unsigned char target_hash[32]={0};
 int target_new=target_record_matches(root,new_payload,target_hash);
 unsigned char report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 int have_report=read_optional(root,PERSIST_UPDATE_BOOT_REPORT_PATH,report,sizeof report-1u,&got);
 int report_ok=0;
 if(have_report){
  report[got]=0;
  if(strstr((const char*)report,"status=PU_OK\n"))report_ok=1;
 }
 if(log_applied||(report_ok&&target_new)){
  fuzz_require(target_new,seed,point,"applied claim has the matching target record");
  fuzz_require(marker_record_matches(root,new_digest),seed,point,"applied claim has the matching APPLIED.MKR record");
  fuzz_require(marker_record_matches(root,target_hash),seed,point,"APPLIED.MKR hash matches target record");
 }
 if(report_ok&&target_new)
  fuzz_require(log_applied,seed,point,"BOOT.RPT applied claim has the matching BOOT.LOG PU_OK record");
}
static void fuzz_check_ok_and_target(const char *root,uint32_t seed,const char *point,
 const struct fuzz_plan *plan,int phase,
 const struct persist_update_boot_entry *entries,size_t count){
 if(phase==0&&plan->point==FUZZ_KILL_AFTER_RENAME){
  expect_target_version(root,new_payload,2);
  expect_absent(root,PERSIST_UPDATE_MARKER_PATH);
  assert_record_payload(root,PERSIST_UPDATE_STAGING_PATH,new_payload,PAYLOAD_LEN);
 }
 if(plan->point==FUZZ_KILL_AFTER_REPORT){
  for(size_t i=0;i<count;i++){
   if(entries[i].code==PU_OK)
    fuzz_require(!memcmp(entries[i].payload_hash,new_hash,8),seed,point,"after-report PU_OK record hash is the applied new target");
  }
  fuzz_require(count>0&&entries[count-1].code==PU_OK,seed,point,"after-report latest log record is PU_OK");
  return;
 }
 for(size_t i=0;i<count;i++){
  if(entries[i].code==PU_OK){
   fuzz_require(phase>=1,seed,point,"PU_OK is reported only after recovery");
   fuzz_require(!memcmp(entries[i].payload_hash,old_hash,8),seed,point,"PU_OK record hash matches target record");
  }
 }
 if(phase>=1){
  unsigned char target[1024];
  size_t got=0;
  read_required(root,TARGET_PATH,target,sizeof target,&got);
  fuzz_require(got==TARGET_RECORD_LEN,seed,point,"target record is complete");
  unsigned char digest[32];
  update_sha256(target+PERSIST_UPDATE_HEADER_SIZE,PAYLOAD_LEN,digest);
  fuzz_require(!memcmp(target+16,digest,32),seed,point,"target record checksum matches payload");
  fuzz_require(!memcmp(digest,old_hash,8),seed,point,"target payload is the restored old payload");
  fuzz_require(!memcmp(entries[count-1].payload_hash,digest,8),seed,point,"final status hash matches target record");
 }
}
static int child_boot_code(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 return (int)persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck);
}
static int child_boot_nospace(const char *root,const char *mode){
 struct disk_update_io d;
 init_io(&d,root);
 if(!strcmp(mode,"target")){
  d.fail_rename_from=TARGET_TEMP_PATH;
  d.fail_rename_to=TARGET_PATH;
  d.fail_rename_reason=1;
 }else if(!strcmp(mode,"temp")){
  d.has_free_bytes=1;
  d.set_free_bytes=TARGET_RECORD_LEN-1u;
 }else if(!strcmp(mode,"marker")){
  d.has_free_bytes=1;
  d.set_free_bytes=TARGET_RECORD_LEN;
 }else return 90;
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 return (int)persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck);
}
static int child_boot_readonly(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 d.read_only=1;
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 enum persist_update_status st=persist_update_boot_report(&d.io,TARGET_PATH,workspace,
  sizeof workspace,&len,&selfcheck);
 if(st!=PU_STAGING_READ_ONLY||selfcheck!=PU_STAGING_READ_ONLY)return 91;
 size_t verified=0;
 if(persist_update_verify(&d.io,TARGET_PATH,workspace,sizeof workspace,&verified)!=PU_OK)return 92;
 return (int)st;
}
static int child_apply_marker_fail(const char *root){
 struct disk_update_io d;
 init_io(&d,root);
 d.fail_write_path=PERSIST_UPDATE_MARKER_PATH;
 d.fail_write_reason=0;
 size_t len=0;
 return (int)persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
  workspace,sizeof workspace,&len);
}
static int child_boot_report_fail(const char *root,int rename_fail){
 struct disk_update_io d;
 init_io(&d,root);
 if(rename_fail){
  d.fail_rename_from=PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH;
  d.fail_rename_to=PERSIST_UPDATE_BOOT_REPORT_PATH;
  d.fail_rename_reason=0;
 }else{
  d.fail_write_path=PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH;
  d.fail_write_reason=0;
 }
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 return (int)persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck);
}
static void dry_run_print_emit(void *ctx,const char *text){
 (void)ctx;
 fputs(text,stdout);
}
static int child_dry_run_mode(const char *root,int mode){
 struct disk_update_io d;
 init_io(&d,root);
 if(mode==1){
  d.fail_write_path=PERSIST_UPDATE_PREV_PATH;
  d.fail_write_reason=3;
 }else if(mode==2){
  d.has_free_bytes=1;
  d.set_free_bytes=TARGET_RECORD_LEN;
 }else if(mode==3){
  d.read_only=1;
 }
 return (int)persist_update_dry_run(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
  workspace,sizeof workspace,dry_run_print_emit,0);
}
static int cli_dry_run(const char *root){
 struct disk_update_io d;
 if(!disk_update_io_init(&d,root))return 2;
 enum persist_update_status st=persist_update_dry_run(&d.io,PERSIST_UPDATE_STAGING_PATH,
  TARGET_PATH,workspace,sizeof workspace,dry_run_print_emit,0);
 return st==PU_OK?0:1;
}
static int child_boot_apply_fuzz(const char *root,unsigned point,size_t partial_bytes){
 struct disk_update_io d;
 init_io(&d,root);
 switch((enum fuzz_kill_point)point){
 case FUZZ_KILL_BEFORE_TEMP:
  d.kill_before_write_path=TARGET_TEMP_PATH;
  break;
 case FUZZ_KILL_PARTIAL_TEMP:
  d.kill_partial_write_path=TARGET_TEMP_PATH;
  d.kill_partial_write_bytes=partial_bytes;
  break;
 case FUZZ_KILL_AFTER_WRITE_BEFORE_FSYNC:
  d.kill_after_write_before_fsync_path=TARGET_TEMP_PATH;
  break;
 case FUZZ_KILL_AFTER_FSYNC_BEFORE_RENAME:
  d.kill_before_rename_from=TARGET_TEMP_PATH;
  d.kill_before_rename_to=TARGET_PATH;
  break;
 case FUZZ_KILL_AFTER_RENAME:
  d.kill_after_rename_from=TARGET_TEMP_PATH;
  d.kill_after_rename_to=TARGET_PATH;
  break;
 case FUZZ_KILL_AFTER_REPORT:
  /* Arm only after apply completes, so the kill lands after the report that
   * says the update was applied, not after the first boot report. */
  break;
 default:
  return 60;
 }
 size_t len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_NO_BACKUP)
  return 61;
 if(persist_update_write(&d.io,PERSIST_UPDATE_STAGING_PATH,new_payload,sizeof new_payload,
                         workspace,sizeof workspace)!=PU_OK)return 62;
 enum persist_update_status applied=persist_update_apply(&d.io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                                                        workspace,sizeof workspace,&len);
 if((enum fuzz_kill_point)point==FUZZ_KILL_AFTER_REPORT){
  if(applied!=PU_APPLIED)return 63;
  d.kill_after_rename_from=PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH;
  d.kill_after_rename_to=PERSIST_UPDATE_BOOT_REPORT_PATH;
  if(persist_update_boot_report(&d.io,TARGET_PATH,workspace,sizeof workspace,&len,&selfcheck)!=PU_OK)
   return 64;
  return 65;
 }
 return 66;
}
static int spawn_child_code(const char *subcommand,const char *root){
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  char *const args[]={self_exe,(char*)subcommand,(char*)root,0};
  execv(self_exe,args);
  _exit(127);
 }
 int status=0;
 while(waitpid(pid,&status,0)<0){
  if(errno!=EINTR)assert(0);
 }
 assert(WIFEXITED(status));
 return WEXITSTATUS(status);
}
static void spawn_fuzz_killed_child(const char *root,unsigned point,size_t partial_bytes){
 char point_arg[16],bytes_arg[32];
 int n=snprintf(point_arg,sizeof point_arg,"%u",point);
 assert(n>0&&(size_t)n<sizeof point_arg);
 n=snprintf(bytes_arg,sizeof bytes_arg,"%zu",partial_bytes);
 assert(n>0&&(size_t)n<sizeof bytes_arg);
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  char *const args[]={self_exe,(char*)"boot-apply-fuzz",(char*)root,point_arg,bytes_arg,0};
  execv(self_exe,args);
  _exit(127);
 }
 int status=0;
 while(waitpid(pid,&status,0)<0){
  if(errno!=EINTR)assert(0);
 }
 assert(WIFSIGNALED(status));
 assert(WTERMSIG(status)==SIGKILL);
}
static const char *fuzz_proof_for(unsigned point){
 switch((enum fuzz_kill_point)point){
 case FUZZ_KILL_BEFORE_TEMP:
  return "apply-reached-before-temp;restored-prev;final-clean";
 case FUZZ_KILL_PARTIAL_TEMP:
  return "apply-reached-partial-temp-not-real;restored-prev;final-clean";
 case FUZZ_KILL_AFTER_WRITE_BEFORE_FSYNC:
  return "apply-reached-temp-written-unflushed;restored-prev;final-clean";
 case FUZZ_KILL_AFTER_FSYNC_BEFORE_RENAME:
  return "apply-reached-temp-fsynced-before-rename;restored-prev;final-clean";
 case FUZZ_KILL_AFTER_RENAME:
  return "apply-reached-target-renamed-unmarked;restored-prev;final-clean";
 case FUZZ_KILL_AFTER_REPORT:
  return "apply-reached-target+marker-durable;report-last;boot2-pu-ok-clean";
 default:
  return "MISS-never-reached-apply";
 }
}
static void fuzz_run_seed(const struct fuzz_plan *plan){
 uint32_t seed=plan->seed;
 const char *point=fuzz_kill_names[plan->point];
 char root[DISK_UPDATE_IO_PATH_CAP];
 char tag[64];
 int n=snprintf(tag,sizeof tag,"fuzz-%u",seed);
 assert(n>0&&(size_t)n<sizeof tag);
 make_root(root,sizeof root,tag);
 prepare_raw(root);
 spawn_fuzz_killed_child(root,plan->point,plan->partial_bytes);
 struct expected_entry expected[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t expected_count=0;
 add_expected_seq(expected,&expected_count,1u,PU_NO_BACKUP,zero_hash,0);
 if(plan->point==FUZZ_KILL_AFTER_REPORT){
  add_expected_seq(expected,&expected_count,2u,PU_SC_REMOVED_ORPHAN_PST,new_hash,0);
  add_expected_seq(expected,&expected_count,3u,PU_SC_REMOVED_PREV,new_hash,0);
  add_expected_seq(expected,&expected_count,4u,PU_OK,new_hash,0);
 }
 expect_boot_log(root,expected,expected_count);
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=fuzz_validate_log(root,seed,point,entries);
 if(plan->point==FUZZ_KILL_AFTER_REPORT)
  fuzz_expect_report(root,seed,point,entries,count,PU_OK,PU_SC_REMOVED_PREV);
 else
  fuzz_expect_report(root,seed,point,entries,count,PU_NO_BACKUP,PU_SC_CLEAN);
 fuzz_check_contents(root,seed,point,plan,0);
 fuzz_check_ok_and_target(root,seed,point,plan,0,entries,count);
 fuzz_check_applied_invariant(root,seed,point,entries,count);
 int st2=spawn_child_code("boot-code",root);
 int st3=0;
 if(plan->point==FUZZ_KILL_AFTER_REPORT){
  fuzz_require(st2==(int)PU_OK,seed,point,"boot 2 after a report kill finds the complete applied update and reports PU_OK");
  add_expected_seq(expected,&expected_count,5u,PU_OK,new_hash,0);
  expect_boot_log(root,expected,expected_count);
  count=fuzz_validate_log(root,seed,point,entries);
  fuzz_expect_report(root,seed,point,entries,count,PU_OK,PU_SC_CLEAN);
  fuzz_check_contents(root,seed,point,plan,1);
  fuzz_check_ok_and_target(root,seed,point,plan,1,entries,count);
  fuzz_check_applied_invariant(root,seed,point,entries,count);
  st3=spawn_child_code("boot-code",root);
  fuzz_require(st3==(int)PU_OK,seed,point,"boot 3 after a report kill stays PU_OK clean");
  add_expected_seq(expected,&expected_count,6u,PU_OK,new_hash,0);
  expect_boot_log(root,expected,expected_count);
  count=fuzz_validate_log(root,seed,point,entries);
  fuzz_expect_report(root,seed,point,entries,count,PU_OK,PU_SC_CLEAN);
  fuzz_check_contents(root,seed,point,plan,2);
  fuzz_check_ok_and_target(root,seed,point,plan,2,entries,count);
  fuzz_check_applied_invariant(root,seed,point,entries,count);
 }else{
  fuzz_require(st2==(int)PU_RESTORED_PREV,seed,point,"recovery boot reports PU_RESTORED_PREV");
  add_expected_seq(expected,&expected_count,2u,PU_SC_REMOVED_ORPHAN_PST,old_hash,0);
  add_expected_seq(expected,&expected_count,3u,PU_SC_KEPT_PREV_IN_USE,old_hash,0);
  add_expected_seq(expected,&expected_count,4u,PU_RESTORED_PREV,old_hash,0);
  expect_boot_log(root,expected,expected_count);
  count=fuzz_validate_log(root,seed,point,entries);
  fuzz_expect_report(root,seed,point,entries,count,PU_RESTORED_PREV,PU_SC_KEPT_PREV_IN_USE);
  fuzz_check_contents(root,seed,point,plan,1);
  fuzz_check_ok_and_target(root,seed,point,plan,1,entries,count);
  fuzz_check_applied_invariant(root,seed,point,entries,count);
  st3=spawn_child_code("boot-code",root);
  fuzz_require(st3==(int)PU_OK,seed,point,"final boot reports PU_OK");
  add_expected_seq(expected,&expected_count,5u,PU_SC_REMOVED_PREV,old_hash,0);
  add_expected_seq(expected,&expected_count,6u,PU_OK,old_hash,0);
  expect_boot_log(root,expected,expected_count);
  count=fuzz_validate_log(root,seed,point,entries);
  fuzz_expect_report(root,seed,point,entries,count,PU_OK,PU_SC_REMOVED_PREV);
  fuzz_check_contents(root,seed,point,plan,2);
  fuzz_check_ok_and_target(root,seed,point,plan,2,entries,count);
  fuzz_check_applied_invariant(root,seed,point,entries,count);
 }
 char partial_buf[32];
 if(plan->point==FUZZ_KILL_PARTIAL_TEMP){
  n=snprintf(partial_buf,sizeof partial_buf,"%zu",plan->partial_bytes);
  assert(n>0&&(size_t)n<sizeof partial_buf);
 }else{
  strcpy(partial_buf,"-");
 }
 printf("seed=%u kill=%s partial=%s boot2=%s boot3=%s proof=%s\n",seed,point,partial_buf,
        persist_update_status_code_name((enum persist_update_status)st2),
        persist_update_status_code_name((enum persist_update_status)st3),
        fuzz_proof_for(plan->point));
 fflush(stdout);
 remove_tree(root);
}
static int run_fuzz_plan_isolated(const struct fuzz_plan *plan){
 fflush(stdout);
 fflush(stderr);
 pid_t pid=fork();
 assert(pid>=0);
 if(pid==0){
  fuzz_run_seed(plan);
  fflush(stdout);
  _exit(0);
 }
 int status=0;
 while(waitpid(pid,&status,0)<0){
  if(errno!=EINTR)assert(0);
 }
 if(!WIFEXITED(status)||WEXITSTATUS(status)!=0){
  fprintf(stderr,
   "FAIL: crash fuzz seed=%u kill=%s broke an invariant; re-run alone with VORAMNIA_FUZZ_SEED=%u ./build/test_persist_update_process\n",
   plan->seed,fuzz_kill_names[plan->point],plan->seed);
  return 0;
 }
 return 1;
}
static int crash_fuzz(void){
 unsigned seen[FUZZ_KILL_POINT_COUNT]={0};
 for(size_t i=0;i<FUZZ_RUN_COUNT;i++){
  struct fuzz_plan plan=fuzz_plan_for(fuzz_seed_list[i]);
  seen[plan.point]++;
  if(!run_fuzz_plan_isolated(&plan))return 0;
 }
 for(unsigned i=0;i<FUZZ_KILL_POINT_COUNT;i++)assert(seen[i]>0);
 puts("PASS: crash fuzz killed 40 fixed seeds across all six points and held every invariant");
 return 1;
}

int main(int argc,char **argv){
 make_payload(old_payload,sizeof old_payload,1);
 make_payload(new_payload,sizeof new_payload,7);
 hash8_of(old_payload,sizeof old_payload,old_hash);
 hash8_of(new_payload,sizeof new_payload,new_hash);
 memset(zero_hash,0,sizeof zero_hash);
#ifdef VORAMNIA_TEST_REPORT_LIMITS
 {
  const char *entry_max_env=getenv("VORAMNIA_REPORT_ENTRY_MAX");
  if(entry_max_env&&*entry_max_env){
   char *end=0;
   errno=0;
   unsigned long value=strtoul(entry_max_env,&end,10);
   if(errno||!end||*end||!value||value>PERSIST_UPDATE_BOOT_REPORT_CAP){
    fprintf(stderr,"invalid VORAMNIA_REPORT_ENTRY_MAX=%s\n",entry_max_env);
    return 2;
   }
   persist_update_test_set_report_entry_max((size_t)value);
  }
 }
#endif
 if(argc==1){
  ssize_t n=readlink("/proc/self/exe",self_exe,sizeof self_exe-1u);
  if(n>0)self_exe[n]=0;
  else assert(realpath(argv[0],self_exe)!=0);
  const char *seed_env=getenv("VORAMNIA_FUZZ_SEED");
  if(seed_env&&*seed_env){
   char *end=0;
   errno=0;
   unsigned long value=strtoul(seed_env,&end,10);
   if(errno||!end||*end||!value||value>0xffffffffUL){
    fprintf(stderr,"invalid VORAMNIA_FUZZ_SEED=%s\n",seed_env);
    return 2;
   }
   uint32_t seed=(uint32_t)value;
   if(!fuzz_seed_known(seed)){
    fprintf(stderr,"unknown fuzz seed %u; use one seed from the fixed list\n",seed);
    return 2;
   }
   struct fuzz_plan plan=fuzz_plan_for(seed);
   if(!run_fuzz_plan_isolated(&plan))return 1;
   printf("PASS: crash fuzz seed=%u kill=%s\n",seed,fuzz_kill_names[plan.point]);
   return 0;
  }
  scenario_a();
  scenario_b();
  scenario_c();
  scenario_d();
  case_torn_log_tail();
  case_full_boot_log();
  case_torn_boot_report();
  case_bad_middle_log_slot();
  case_kill_during_temp_write();
  case_upgrade_old_staging_set();
  case_legacy_report_torn_last_line();
  case_legacy_report_missing_history_line();
  case_unknown_report_format();
  case_format2_report_downgrade_guard();
  case_report_cap_long_history();
  case_single_entry_shortened();
  case_log_wrap_visible_once();
  case_unknown_report_rotation();
  case_untrusted_wrong_magic();
  case_untrusted_future_version();
  case_untrusted_reorder_repeat();
  case_untrusted_future_no_overwrite();
  case_untrusted_all_invalid();
  case_out_of_space_before_replace();
  case_staging_read_only();
  case_marker_failure_after_target();
  case_report_write_failure();
  case_report_rename_failure();
  case_unexpected_file_named();
  case_dry_run_good();
  case_dry_run_blockers();
  case_dry_run_twice();
  if(!crash_fuzz())return 1;
  puts("PASS: persistent process harness proves four staging scenarios, five torn-write cases, five report-upgrade cases, four cap-pressure cases, five untrusted-slot cases, five unwritable-staging cases, one unexpected-file naming case, seven dry-run child-process cases, and the 40-seed crash fuzz using real directory-backed files and separate child processes");
  return 0;
 }
 if(argc==3){
  if(!strcmp(argv[1],"--dry-run"))return cli_dry_run(argv[2]);
  if(!strcmp(argv[1],"dry-run"))return child_dry_run_mode(argv[2],0);
  if(!strcmp(argv[1],"dry-run-backup-fail"))return child_dry_run_mode(argv[2],1);
  if(!strcmp(argv[1],"dry-run-nospace"))return child_dry_run_mode(argv[2],2);
  if(!strcmp(argv[1],"dry-run-readonly"))return child_dry_run_mode(argv[2],3);
  if(!strcmp(argv[1],"boot"))return child_boot(argv[2]);
  if(!strcmp(argv[1],"boot-code"))return child_boot_code(argv[2]);
  if(!strcmp(argv[1],"boot-nospace-target"))return child_boot_nospace(argv[2],"target");
  if(!strcmp(argv[1],"boot-nospace-temp"))return child_boot_nospace(argv[2],"temp");
  if(!strcmp(argv[1],"boot-nospace-marker"))return child_boot_nospace(argv[2],"marker");
  if(!strcmp(argv[1],"boot-readonly"))return child_boot_readonly(argv[2]);
  if(!strcmp(argv[1],"apply-marker-fail"))return child_apply_marker_fail(argv[2]);
  if(!strcmp(argv[1],"boot-report-write-fail"))return child_boot_report_fail(argv[2],0);
  if(!strcmp(argv[1],"boot-report-rename-fail"))return child_boot_report_fail(argv[2],1);
  if(!strcmp(argv[1],"boot-apply"))return child_boot_apply(argv[2]);
  if(!strcmp(argv[1],"boot-apply-rollback-ready"))return child_boot_apply_rollback_ready(argv[2]);
  if(!strcmp(argv[1],"boot-apply-crash"))return child_boot_apply_crash(argv[2]);
  if(!strcmp(argv[1],"boot-apply-crash-partial"))return child_boot_apply_crash_partial(argv[2]);
 }
 if(argc==5&&!strcmp(argv[1],"boot-apply-fuzz")){
  char *end=0;
  errno=0;
  unsigned long point=strtoul(argv[3],&end,10);
  if(errno||!end||*end||point>=(unsigned long)FUZZ_KILL_POINT_COUNT)return 64;
  end=0;
  errno=0;
  unsigned long partial_bytes=strtoul(argv[4],&end,10);
  if(errno||!end||*end||!partial_bytes||partial_bytes>=TARGET_RECORD_LEN)return 65;
  return child_boot_apply_fuzz(argv[2],(unsigned)point,(size_t)partial_bytes);
 }
 fprintf(stderr,"usage: %s --dry-run <root> | [boot|boot-code|boot-nospace-target|boot-nospace-temp|boot-nospace-marker|boot-readonly|dry-run|dry-run-backup-fail|dry-run-nospace|dry-run-readonly|apply-marker-fail|boot-report-write-fail|boot-report-rename-fail|boot-apply|boot-apply-crash|boot-apply-crash-partial|boot-apply-rollback-ready <root> | boot-apply-fuzz <root> <point> <partial-bytes>]\n",argv[0]);
 return 2;
}
