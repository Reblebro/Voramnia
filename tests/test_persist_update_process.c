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
 enum persist_update_status code;
 unsigned char hash[8];
 const char *detail;
};
static void add_expected(struct expected_entry *list,size_t *count,
 enum persist_update_status code,const unsigned char *hash,const char *detail){
 assert(*count<PERSIST_UPDATE_BOOT_LOG_SLOTS);
 list[*count].code=code;
 if(hash)memcpy(list[*count].hash,hash,8);
 else memset(list[*count].hash,0,8);
 list[*count].detail=detail;
 (*count)++;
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
  assert(entries[i].sequence==(uint32_t)(i+1u));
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

static void maybe_print_scenario_b(const char *root){
 if(!getenv("VORAMNIA_SHOW_SCENARIO_B"))return;
 unsigned char report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 read_required(root,PERSIST_UPDATE_BOOT_REPORT_PATH,report,sizeof report,&got);
 printf("SCENARIO_B_BOOT_RPT_BEGIN\n%.*sSCENARIO_B_BOOT_RPT_END\n",(int)got,(const char*)report);
 struct disk_update_io d;
 init_io(&d,root);
 struct log_capture capture={0};
 persist_update_boot_log_dump(&d.io,capture_emit,&capture,workspace,sizeof workspace);
 printf("SCENARIO_B_BOOT_LOG_BEGIN\n%sSCENARIO_B_BOOT_LOG_END\n",capture.text);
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
 maybe_print_scenario_b(root);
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
 remove_tree(root);
 puts("PASS: persistent process scenario D mismatch reported unchanged twice");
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
  puts("PASS: persistent process harness proves four staging scenarios using real directory-backed files and separate child processes");
  return 0;
 }
 if(argc==3){
  if(!strcmp(argv[1],"boot"))return child_boot(argv[2]);
  if(!strcmp(argv[1],"boot-apply"))return child_boot_apply(argv[2]);
  if(!strcmp(argv[1],"boot-apply-rollback-ready"))return child_boot_apply_rollback_ready(argv[2]);
  if(!strcmp(argv[1],"boot-apply-crash"))return child_boot_apply_crash(argv[2]);
 }
 fprintf(stderr,"usage: %s [boot|boot-apply|boot-apply-crash|boot-apply-rollback-ready <root>]\n",argv[0]);
 return 2;
}
