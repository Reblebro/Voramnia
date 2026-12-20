#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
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
 enum persist_update_status code,const unsigned char hash8[8],const char *detail){
 memset(slot,0,PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE);
 memcpy(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8);
 put_le32_bytes(slot+8,PERSIST_UPDATE_BOOT_LOG_VERSION);
 put_le32_bytes(slot+12,seq);
 put_le32_bytes(slot+16,(uint32_t)code);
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
static void init_io(struct disk_update_io *d,const char *root){
 assert(disk_update_io_init(d,root));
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
 printf("=== %s final BOOT.RPT (%s) ===\n",label,summary);
 fwrite(report,1,got,stdout);
 if(!got||report[got-1]!='\n')putchar('\n');
 printf("=== end %s ===\n",label);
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
  "format=1\n"
  "boot=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=3\n"
  "boot=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 status=PU_SC_REMOVED_PREV\n"
  "boot=3 status=PU_OK\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 status=PU_SC_REMOVED_PREV\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_OK,new_hash,0);
 expect_boot_log(root,log_entries,log_count);
 const enum persist_update_status statuses[]={PU_OK,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,2);
 dump_scenario("Scenario A",root,"2 process boots; boot 1=PU_OK, boot 2=PU_OK; history numbers are BOOT.LOG records");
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
  "format=1\n"
  "boot=1\n"
  "status=PU_NO_BACKUP\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 status=PU_NO_BACKUP\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_RESTORED_PREV\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_RESTORED_PREV\n"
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
  "format=1\n"
  "boot=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_RESTORED_PREV\n"
  "boot=5 status=PU_SC_REMOVED_PREV\n"
  "boot=6 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 const enum persist_update_status statuses[]={PU_NO_BACKUP,PU_RESTORED_PREV,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario B",root,"3 process boots; boot 1=PU_NO_BACKUP, boot 2=PU_RESTORED_PREV, boot 3=PU_OK; history numbers are BOOT.LOG records");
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
  "format=1\n"
  "boot=1\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 status=PU_OK\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_ROLLED_BACK\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_ROLLED_BACK\n"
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
  "format=1\n"
  "boot=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_ROLLED_BACK\n"
  "boot=5 status=PU_SC_REMOVED_PREV\n"
  "boot=6 status=PU_OK\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_SC_REMOVED_PREV,old_hash,0);
 add_expected(log_entries,&log_count,PU_OK,old_hash,0);
 expect_boot_log(root,log_entries,log_count);
 expect_absent(root,PERSIST_UPDATE_PREV_PATH);
 assert_record_payload(root,TARGET_PATH,old_payload,sizeof old_payload);
 assert_marker_payload(root,old_payload,sizeof old_payload);
 const enum persist_update_status statuses[]={PU_OK,PU_ROLLED_BACK,PU_OK};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario C",root,"3 process boots; boot 1=PU_OK, boot 2=PU_ROLLED_BACK, boot 3=PU_OK; history numbers are BOOT.LOG records");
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
  "format=1\n"
  "boot=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=3\n"
  "boot=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 status=PU_SC_REMOVED_PREV\n"
  "boot=3 status=PU_OK\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target invalid)\n"
  "history=4\n"
  "boot=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 status=PU_SC_REMOVED_PREV\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_STATE_MISMATCH\n"
  "end\n");
 const char *detail="mismatch=APPLIED.MKR stale (target invalid)";
 add_expected(log_entries,&log_count,PU_STATE_MISMATCH,zero_hash,detail);
 expect_boot_log(root,log_entries,log_count);
 expect_snapshot_unchanged(root,&snap);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=5\n"
  "status=PU_STATE_MISMATCH\n"
  "selfcheck=PU_STATE_MISMATCH\n"
  "mismatch=APPLIED.MKR stale (target invalid)\n"
  "history=5\n"
  "boot=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=2 status=PU_SC_REMOVED_PREV\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_STATE_MISMATCH\n"
  "boot=5 status=PU_STATE_MISMATCH\n"
  "end\n");
 add_expected(log_entries,&log_count,PU_STATE_MISMATCH,zero_hash,detail);
 expect_boot_log(root,log_entries,log_count);
 expect_snapshot_unchanged(root,&snap);
 const enum persist_update_status statuses[]={PU_OK,PU_STATE_MISMATCH,PU_STATE_MISMATCH};
 expect_status_sequence(log_entries,log_count,statuses,3);
 dump_scenario("Scenario D",root,"3 process boots; boot 1=PU_OK, boot 2=PU_STATE_MISMATCH, boot 3=PU_STATE_MISMATCH; history numbers are BOOT.LOG records");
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
  "format=1\n"
  "boot=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=2\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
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
 build_log_slot(partial,3u,PU_OK,old_hash,0);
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
  "format=1\n"
  "boot=3\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=3\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
  "boot=3 status=PU_OK\n"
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
  "format=1\n"
  "boot=8\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=8\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_OK\n"
  "boot=5 status=PU_OK\n"
  "boot=6 status=PU_OK\n"
  "boot=7 status=PU_OK\n"
  "boot=8 status=PU_OK\n"
  "end\n");
 struct expected_entry fill_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t fill_count=0;
 for(uint32_t seq=1;seq<=8u;seq++)add_expected_seq(fill_entries,&fill_count,seq,PU_OK,old_hash,0);
 expect_boot_log(root,fill_entries,fill_count);
 assert_log_file_size(root,PERSIST_UPDATE_BOOT_LOG_CAP);
 spawn_child("boot",root);
 expect_report(root,
  "VORAMNIA BOOT REPORT\n"
  "format=1\n"
  "boot=9\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=8\n"
  "boot=2 status=PU_OK\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_OK\n"
  "boot=5 status=PU_OK\n"
  "boot=6 status=PU_OK\n"
  "boot=7 status=PU_OK\n"
  "boot=8 status=PU_OK\n"
  "boot=9 status=PU_OK\n"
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
 const char fake[]="VORAMNIA BOOT REPORT\nformat=1\nboot=99\nstatus=PU_BAD_CHECKSUM\n";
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
  "format=1\n"
  "boot=2\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_TMP\n"
  "history=2\n"
  "boot=1 status=PU_SC_REMOVED_TMP\n"
  "boot=2 status=PU_OK\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 status=PU_OK\n"
  "boot=2 status=PU_OK\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_OK\n"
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
  "format=1\n"
  "boot=5\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=4\n"
  "boot=1 status=PU_OK\n"
  "boot=3 status=PU_OK\n"
  "boot=4 status=PU_OK\n"
  "boot=5 status=PU_OK\n"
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
  "format=1\n"
  "boot=1\n"
  "status=PU_NO_BACKUP\n"
  "selfcheck=PU_SC_CLEAN\n"
  "history=1\n"
  "boot=1 status=PU_NO_BACKUP\n"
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
  "format=1\n"
  "boot=4\n"
  "status=PU_RESTORED_PREV\n"
  "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
  "history=4\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_RESTORED_PREV\n"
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
  "format=1\n"
  "boot=6\n"
  "status=PU_OK\n"
  "selfcheck=PU_SC_REMOVED_PREV\n"
  "history=6\n"
  "boot=1 status=PU_NO_BACKUP\n"
  "boot=2 status=PU_SC_REMOVED_ORPHAN_PST\n"
  "boot=3 status=PU_SC_KEPT_PREV_IN_USE\n"
  "boot=4 status=PU_RESTORED_PREV\n"
  "boot=5 status=PU_SC_REMOVED_PREV\n"
  "boot=6 status=PU_OK\n"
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

int main(int argc,char **argv){
 make_payload(old_payload,sizeof old_payload,1);
 make_payload(new_payload,sizeof new_payload,7);
 hash8_of(old_payload,sizeof old_payload,old_hash);
 hash8_of(new_payload,sizeof new_payload,new_hash);
 memset(zero_hash,0,sizeof zero_hash);
 if(argc==1){
  ssize_t n=readlink("/proc/self/exe",self_exe,sizeof self_exe-1u);
  if(n>0)self_exe[n]=0;
  else assert(realpath(argv[0],self_exe)!=0);
  scenario_a();
  scenario_b();
  scenario_c();
  scenario_d();
  case_torn_log_tail();
  case_full_boot_log();
  case_torn_boot_report();
  case_bad_middle_log_slot();
  case_kill_during_temp_write();
  puts("PASS: persistent process harness proves four staging scenarios and five torn-write cases using real directory-backed files and separate child processes");
  return 0;
 }
 if(argc==3){
  if(!strcmp(argv[1],"boot"))return child_boot(argv[2]);
  if(!strcmp(argv[1],"boot-apply"))return child_boot_apply(argv[2]);
  if(!strcmp(argv[1],"boot-apply-rollback-ready"))return child_boot_apply_rollback_ready(argv[2]);
  if(!strcmp(argv[1],"boot-apply-crash"))return child_boot_apply_crash(argv[2]);
  if(!strcmp(argv[1],"boot-apply-crash-partial"))return child_boot_apply_crash_partial(argv[2]);
 }
 fprintf(stderr,"usage: %s [boot|boot-apply|boot-apply-crash|boot-apply-crash-partial|boot-apply-rollback-ready <root>]\n",argv[0]);
 return 2;
}
