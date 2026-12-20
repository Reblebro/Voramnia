#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "persist_update.h"
#include "update_manifest.h"

/* Test-only fault-injection harness for the persistent update staging and
 * crash-safe apply path. It injects I/O faults and power cuts through the
 * signed_update_io callbacks, then proves the target and backup state is one
 * that persist_update_boot can handle. Production code is not modified by
 * this harness. */
enum { MAX_FILES=8, MAX_FILE=(SIGNED_UPDATE_PAYLOAD_LIMIT+128u) };
#define TARGET_PATH "EFI/BOOT/BOOTX64.EFI"
#define TARGET_TEMP_PATH "EFI/BOOT/BOOTX64.EFI.TMP"

struct file { char path[128]; unsigned char data[MAX_FILE]; size_t len; int used; };
struct fake {
 struct file files[MAX_FILES];
 const char *short_path;
 size_t short_len;
 const char *corrupt_path;
 size_t corrupt_offset;
 unsigned char corrupt_xor;
 const char *fail_rename_from;
 const char *fail_rename_to;
 const char *cut_before_write_path;
 const char *cut_partial_write_path;
 size_t cut_partial_len;
 int cut_before_rename_target;
 int cut_after_rename_target;
 int target_rename_seen;
 int read_fault_after_rename; /* 1 = corrupt persisted target, 2 = I/O error */
 int read_fault_done;
 unsigned writes,renames,deletes,reads;
};
static struct fake fs;
static jmp_buf cut_env;
static int cut_armed,cut_fired;
static unsigned char old_target[256],payload_a[256],payload_b[256];
static unsigned char workspace[PERSIST_UPDATE_WORKSPACE_SIZE];
/* Test-only checkpoint: set after persist_update_boot returns. This is
 * separate from the production APPLIED.MKR completion marker; the restore cut
 * stops after the restored target rename before boot verifies and writes the
 * production marker. */
static int boot_returned_checkpoint;

static struct file*find(const char*path){
 for(unsigned i=0;i<MAX_FILES;i++)if(fs.files[i].used&&!strcmp(fs.files[i].path,path))
  return &fs.files[i];
 return 0;
}
static void put_record_raw(const char*path,const unsigned char*payload,size_t len){
 assert(len<=SIGNED_UPDATE_PAYLOAD_LIMIT);
 unsigned char digest[32];update_sha256(payload,len,digest);
 struct file*f=find(path);
 if(!f){for(unsigned i=0;i<MAX_FILES;i++)if(!fs.files[i].used){f=&fs.files[i];break;}}
 assert(f);memset(f,0,sizeof *f);strcpy(f->path,path);
 memcpy(f->data,PERSIST_UPDATE_MAGIC,8);
 f->data[8]=(unsigned char)PERSIST_UPDATE_LEGACY_VERSION;f->data[9]=0;f->data[10]=0;f->data[11]=0;
 f->data[12]=(unsigned char)len;f->data[13]=(unsigned char)(len>>8);
 f->data[14]=(unsigned char)(len>>16);f->data[15]=(unsigned char)(len>>24);
 memcpy(f->data+16,digest,32);
 memcpy(f->data+PERSIST_UPDATE_HEADER_SIZE,payload,len);
 f->len=PERSIST_UPDATE_HEADER_SIZE+len;f->used=1;
}
static void make_payload(unsigned char*out,unsigned char seed){
 for(unsigned i=0;i<256;i++)out[i]=(unsigned char)(seed+i*3u);
}
static void power_cut(void){
 if(cut_armed){cut_armed=0;cut_fired=1;longjmp(cut_env,1);}
}
static int fake_read(void*ctx,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct fake*f=ctx;f->reads++;
 struct file*file=find(path);
 if(!file)return 0;
 if(file->len>cap)return -2;
 if(file->len)memcpy(buf,file->data,file->len);
 if(!strcmp(path,TARGET_PATH)&&f->target_rename_seen&&f->read_fault_after_rename&&!f->read_fault_done){
  f->read_fault_done=1;
  if(f->read_fault_after_rename==1){
   size_t off=PERSIST_UPDATE_HEADER_SIZE+3;
   if(off<file->len){file->data[off]^=0x5A;buf[off]^=0x5A;}
  }else{
   return -1;
  }
 }
 *got=file->len;
 return 1;
}
static int fake_write(void*ctx,const char*path,const unsigned char*buf,size_t len){
 struct fake*f=ctx;f->writes++;
 if(f->cut_before_write_path&&!strcmp(f->cut_before_write_path,path))power_cut();
 assert(len<=MAX_FILE);
 struct file*file=find(path);
 if(!file){for(unsigned i=0;i<MAX_FILES;i++)if(!f->files[i].used){file=&f->files[i];break;}}
 assert(file);memset(file,0,sizeof *file);strcpy(file->path,path);file->used=1;
 int short_write=f->short_path&&!strcmp(f->short_path,path)&&f->short_len<len;
 int partial_cut=f->cut_partial_write_path&&!strcmp(f->cut_partial_write_path,path);
 size_t n=len;
 if(short_write)n=f->short_len;
 if(partial_cut&&f->cut_partial_len<len)n=f->cut_partial_len;
 if(n)memcpy(file->data,buf,n);
 file->len=n;
 if(f->corrupt_path&&!strcmp(f->corrupt_path,path)&&n==len&&f->corrupt_offset<len)
  file->data[f->corrupt_offset]^=f->corrupt_xor;
 if(partial_cut)power_cut();
 if(short_write)return 0;
 return 1;
}
static int fake_rename(void*ctx,const char*from,const char*to){
 struct fake*f=ctx;f->renames++;
 if(f->fail_rename_from&&f->fail_rename_to&&
    !strcmp(f->fail_rename_from,from)&&!strcmp(f->fail_rename_to,to))return 0;
 if(!strcmp(to,TARGET_PATH)&&f->cut_before_rename_target)power_cut();
 struct file*src=find(from);
 if(!src)return 0;
 struct file*dst=find(to);
 if(!dst){for(unsigned i=0;i<MAX_FILES;i++)if(!f->files[i].used){dst=&f->files[i];break;}}
 assert(dst);
 if(src==dst&&!strcmp(from,to))return 1;
 size_t len=src->len;unsigned char data[MAX_FILE];memcpy(data,src->data,len);
 src->used=0;
 memset(dst,0,sizeof *dst);strcpy(dst->path,to);
 memcpy(dst->data,data,len);dst->len=len;dst->used=1;
 if(!strcmp(to,TARGET_PATH)){
  f->target_rename_seen=1;
  if(f->cut_after_rename_target)power_cut();
 }
 return 1;
}
static int fake_delete(void*ctx,const char*path){
 struct fake*f=ctx;f->deletes++;
 struct file*file=find(path);
 if(file)file->used=0;
 return 1;
}
static int fake_list(void*ctx,const char*path,void(*visit)(void*,const char*),void*visit_ctx){
 struct fake*f=ctx;
 if(!f||!path||!visit)return 0;
 size_t n=strlen(path);
 for(unsigned i=0;i<MAX_FILES;i++){
  if(!f->files[i].used)continue;
  if(strncmp(f->files[i].path,path,n)||f->files[i].path[n]!='/')continue;
  const char*name=f->files[i].path+n+1;
  if(!*name||strchr(name,'/'))continue;
  visit(visit_ctx,name);
 }
 return 1;
}
static int fake_free(void*ctx,uint64_t*out){(void)ctx;*out=16u*1024u*1024u;return 1;}

static struct signed_update_io make_io(void){
 struct signed_update_io io={&fs,fake_read,fake_write,0,fake_free,fake_rename,fake_delete,fake_list,0,0};
 return io;
}
static void reset_fs(void){
 memset(&fs,0,sizeof fs);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 put_record_raw(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 cut_armed=cut_fired=0;boot_returned_checkpoint=0;
}
static int record_valid(const char*path){
 struct file*f=find(path);
 if(!f||f->len<PERSIST_UPDATE_HEADER_SIZE)return 0;
 if(memcmp(f->data,PERSIST_UPDATE_MAGIC,8))return 0;
 uint32_t ver=(uint32_t)f->data[8]|(uint32_t)f->data[9]<<8|(uint32_t)f->data[10]<<16|(uint32_t)f->data[11]<<24;
 uint32_t len=(uint32_t)f->data[12]|(uint32_t)f->data[13]<<8|(uint32_t)f->data[14]<<16|(uint32_t)f->data[15]<<24;
 if((ver!=PERSIST_UPDATE_VERSION&&ver!=PERSIST_UPDATE_LEGACY_VERSION)||
    !len||len>SIGNED_UPDATE_PAYLOAD_LIMIT)return 0;
 if(f->len!=PERSIST_UPDATE_HEADER_SIZE+(size_t)len)return 0;
 unsigned char digest[32];update_sha256(f->data+PERSIST_UPDATE_HEADER_SIZE,len,digest);
 return !memcmp(digest,f->data+16,32);
}
static int payload_is(const char*path,const unsigned char*payload,size_t len){
 struct file*f=find(path);
 if(!f||f->len!=PERSIST_UPDATE_HEADER_SIZE+len)return 0;
 if(!record_valid(path))return 0;
 return !memcmp(f->data+PERSIST_UPDATE_HEADER_SIZE,payload,len);
}
static int marker_is(const unsigned char*payload,size_t len){
 struct file*f=find(PERSIST_UPDATE_MARKER_PATH);
 if(!f||f->len!=PERSIST_UPDATE_MARKER_SIZE)return 0;
 if(memcmp(f->data,PERSIST_UPDATE_MARKER_MAGIC,8))return 0;
 uint32_t ver=(uint32_t)f->data[8]|(uint32_t)f->data[9]<<8|(uint32_t)f->data[10]<<16|(uint32_t)f->data[11]<<24;
 if(ver!=PERSIST_UPDATE_MARKER_VERSION)return 0;
 unsigned char digest[32];update_sha256(payload,len,digest);
 return !memcmp(f->data+12,digest,32);
}
static size_t snapshot_target(unsigned char*out){
 struct file*f=find(TARGET_PATH);
 if(!f)return 0;
 memcpy(out,f->data,f->len);
 return f->len;
}
static int target_bytes_are(const unsigned char*data,size_t len){
 struct file*f=find(TARGET_PATH);
 return f&&f->len==len&&!memcmp(f->data,data,len);
}

enum boot_outcome {
 OUT_UNSAFE=0,
 OUT_OLD_UNCHANGED,
 OUT_RESTORED_PREV,
 OUT_NO_BACKUP_UNTOUCHED,
 OUT_NEW_VERIFIED
};
static const char*outcome_name(enum boot_outcome o){
 switch(o){
 case OUT_OLD_UNCHANGED:return "old-target-unchanged";
 case OUT_RESTORED_PREV:return "restored-prev";
 case OUT_NO_BACKUP_UNTOUCHED:return "no-backup-untouched";
 case OUT_NEW_VERIFIED:return "new-target-verified";
 default:return "UNSAFE";
 }
}
static void clear_faults(void){
 fs.short_path=0;fs.short_len=0;
 fs.corrupt_path=0;fs.corrupt_offset=0;fs.corrupt_xor=0;
 fs.fail_rename_from=0;fs.fail_rename_to=0;
 fs.cut_before_write_path=0;fs.cut_partial_write_path=0;fs.cut_partial_len=0;
 fs.cut_before_rename_target=0;fs.cut_after_rename_target=0;fs.target_rename_seen=0;
 fs.read_fault_after_rename=0;fs.read_fault_done=0;
}
static enum boot_outcome boot_and_classify(struct signed_update_io*io,
 const unsigned char*target_before,size_t target_before_len,
 const unsigned char*expected_new,size_t expected_new_len,
 enum persist_update_status*status_out,size_t*payload_len_out){
 clear_faults();
 size_t len=0;
 enum persist_update_status st=persist_update_boot(io,TARGET_PATH,workspace,sizeof workspace,&len);
 boot_returned_checkpoint=1;
 if(status_out)*status_out=st;
 if(payload_len_out)*payload_len_out=len;
 assert(!find(TARGET_TEMP_PATH));
 if(st==PU_RESTORED_PREV)
  return payload_is(TARGET_PATH,old_target,sizeof old_target)?OUT_RESTORED_PREV:OUT_UNSAFE;
 if(st==PU_NO_BACKUP){
  if(!record_valid(TARGET_PATH)&&target_bytes_are(target_before,target_before_len))
   return OUT_NO_BACKUP_UNTOUCHED;
  return OUT_UNSAFE;
 }
 if(st==PU_OK){
  if(payload_is(TARGET_PATH,old_target,sizeof old_target))return OUT_OLD_UNCHANGED;
  if(expected_new&&payload_is(TARGET_PATH,expected_new,expected_new_len))return OUT_NEW_VERIFIED;
  return OUT_UNSAFE;
 }
 return OUT_UNSAFE;
}
static void assert_listed_outcome(enum boot_outcome o){
 if(o!=OUT_OLD_UNCHANGED&&o!=OUT_RESTORED_PREV&&o!=OUT_NO_BACKUP_UNTOUCHED){
  fprintf(stderr,"unexpected boot outcome: %s\n",outcome_name(o));
  assert(0);
 }
}
static int apply_with_cut(struct signed_update_io*io,enum persist_update_status*status_out){
 cut_fired=0;
 if(setjmp(cut_env)==0){
  cut_armed=1;
  enum persist_update_status st=persist_update_apply(io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                                                     workspace,sizeof workspace,0);
  cut_armed=0;
  if(status_out)*status_out=st;
  return 0;
 }
 cut_armed=0;
 if(status_out)*status_out=PU_IO_ERROR;
 return cut_fired;
}
static int boot_with_cut(struct signed_update_io*io,enum persist_update_status*status_out){
 cut_fired=0;
 if(setjmp(cut_env)==0){
  cut_armed=1;
  size_t len=0;
  enum persist_update_status st=persist_update_boot(io,TARGET_PATH,workspace,sizeof workspace,&len);
  cut_armed=0;
  boot_returned_checkpoint=1;
  if(status_out)*status_out=st;
  return 0;
 }
 cut_armed=0;
 if(status_out)*status_out=PU_IO_ERROR;
 return cut_fired;
}

static enum boot_outcome boot_after_fault(struct signed_update_io*io,
 const unsigned char*target_before,size_t target_before_len,
 const unsigned char*expected_new,size_t expected_new_len){
 enum persist_update_status st=PU_IO_ERROR;size_t len=0;
 enum boot_outcome o=boot_and_classify(io,target_before,target_before_len,
                                       expected_new,expected_new_len,&st,&len);
 if(o==OUT_UNSAFE){
  fprintf(stderr,"unsafe boot state: status=%d (%s) outcome=%s\n",
          (int)st,persist_update_status_text(st),outcome_name(o));
  assert(0);
 }
 assert_listed_outcome(o);
 return o;
}

int main(void){
 struct signed_update_io io=make_io();
 make_payload(old_target,1);make_payload(payload_a,7);make_payload(payload_b,99);
 unsigned char before[MAX_FILE];size_t before_len=0;

 /* 1a. Backup write stops partway with a short write. */
 reset_fs();before_len=snapshot_target(before);
 fs.short_path=PERSIST_UPDATE_PREV_PATH;fs.short_len=100;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&find(PERSIST_UPDATE_PREV_PATH)->len==100);
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness backup short write leaves old target booting unchanged");

 /* 1b. Backup write completes with a bad checksum. */
 reset_fs();before_len=snapshot_target(before);
 fs.corrupt_path=PERSIST_UPDATE_PREV_PATH;
 fs.corrupt_offset=PERSIST_UPDATE_HEADER_SIZE+5;fs.corrupt_xor=0x5A;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&!record_valid(PERSIST_UPDATE_PREV_PATH));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness backup bad checksum leaves old target booting unchanged");

 /* 2. Temp payload write stops partway. */
 reset_fs();before_len=snapshot_target(before);
 fs.short_path=TARGET_TEMP_PATH;fs.short_len=100;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness temp payload short write leaves old target booting unchanged");

 /* 3. Rename into place fails. */
 reset_fs();before_len=snapshot_target(before);
 fs.fail_rename_from=TARGET_TEMP_PATH;fs.fail_rename_to=TARGET_PATH;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness rename into place fails and old target boots unchanged");

 /* 4a. Read-back verify after rename sees a corrupted target record. */
 reset_fs();before_len=snapshot_target(before);
 fs.read_fault_after_rename=1;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(!record_valid(TARGET_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness read-back bad checksum after rename restores PREV with PU_RESTORED_PREV");

 /* 4b. Read-back verify after rename hits an I/O error while the renamed
  * target record itself is intact. The completion marker was not written, so
  * boot restores PREV.BIN with PU_RESTORED_PREV. */
 reset_fs();before_len=snapshot_target(before);
 fs.read_fault_after_rename=2;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_IO_ERROR);
 assert(payload_is(TARGET_PATH,payload_a,sizeof payload_a));
 assert(!find(PERSIST_UPDATE_MARKER_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(marker_is(old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness read-back I/O error after rename restores PREV with PU_RESTORED_PREV");

 /* 4d. Power loss partway through the completion marker write leaves a
  * partial marker; boot treats it as no marker and restores PREV. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_partial_write_path=PERSIST_UPDATE_MARKER_PATH;fs.cut_partial_len=12;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,payload_a,sizeof payload_a));
 assert(find(PERSIST_UPDATE_MARKER_PATH)&&find(PERSIST_UPDATE_MARKER_PATH)->len==12);
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(marker_is(old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness partway marker write restores PREV with PU_RESTORED_PREV");

 /* 4c. Corrupt target and corrupt backup reports PU_NO_BACKUP without
  * touching the target bytes. */
 reset_fs();
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+2]^=0x11;
 put_record_raw(PERSIST_UPDATE_PREV_PATH,payload_b,sizeof payload_b);
 find(PERSIST_UPDATE_PREV_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+4]^=0x22;
 before_len=snapshot_target(before);
 enum persist_update_status no_st=PU_OK;size_t no_len=0;
 enum boot_outcome no_o=boot_and_classify(&io,before,before_len,payload_a,sizeof payload_a,&no_st,&no_len);
 assert(no_o==OUT_NO_BACKUP_UNTOUCHED&&no_st==PU_NO_BACKUP);
 assert(target_bytes_are(before,before_len));
 puts("PASS: fault harness corrupt target and backup reports PU_NO_BACKUP without touching target");

 /* 5a. Power loss after the backup is written and verified, before the
  * payload temp write begins. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_before_write_path=TARGET_TEMP_PATH;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 puts("PASS: fault harness power cut after backup before payload boots old target unchanged");

 /* 5b. Power loss after the payload is renamed into the target, before the
  * post-rename verify and marker write run. Boot sees a valid version 2
  * target with no marker and restores PREV.BIN with PU_RESTORED_PREV. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_after_rename_target=1;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,payload_a,sizeof payload_a));
 assert(!find(PERSIST_UPDATE_MARKER_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(marker_is(old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness power cut after rename before verify restores PREV with PU_RESTORED_PREV");

 /* 5c. Power loss after rename before verify with a torn target record on
  * media restores PREV.BIN with PU_RESTORED_PREV. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_after_rename_target=1;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,payload_a,sizeof payload_a));
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+9]^=0x77;
 enum persist_update_status torn_st=PU_OK;size_t torn_len=0;
 enum boot_outcome torn_o=boot_and_classify(&io,before,before_len,payload_a,sizeof payload_a,&torn_st,&torn_len);
 assert(torn_o==OUT_RESTORED_PREV&&torn_st==PU_RESTORED_PREV&&torn_len==sizeof old_target);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 puts("PASS: fault harness power cut after rename before verify with torn target restores PREV");

 /* 5d. Power loss after the backup restore rename, before boot returns and
  * before the restore completion marker is written. The restored target has
  * no marker, so the next boot restores PREV again, writes the marker, and the
  * boot after that validates the restored target clean and removes PREV. */
 reset_fs();
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+11]^=0x33;
 put_record_raw(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 before_len=snapshot_target(before);
 fs.cut_after_rename_target=1;
 enum persist_update_status restore_st=PU_IO_ERROR;
 assert(boot_with_cut(&io,&restore_st)==1);
 assert(cut_fired);
 assert(boot_returned_checkpoint==0);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_MARKER_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 /* next start sees no marker and restores PREV again, then writes marker */
 enum persist_update_status restore_retry_st=PU_IO_ERROR;size_t restore_retry_len=0;
 enum boot_outcome restore_retry_o=boot_and_classify(&io,before,before_len,payload_a,sizeof payload_a,&restore_retry_st,&restore_retry_len);
 assert(restore_retry_o==OUT_RESTORED_PREV&&restore_retry_st==PU_RESTORED_PREV&&restore_retry_len==sizeof old_target);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(marker_is(old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 /* following start validates the restored target clean */
 enum persist_update_status next_st=PU_IO_ERROR;size_t next_len=0;
 enum boot_outcome next_o=boot_and_classify(&io,before,before_len,payload_a,sizeof payload_a,&next_st,&next_len);
 assert(next_o==OUT_OLD_UNCHANGED&&next_st==PU_OK&&next_len==sizeof old_target);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(marker_is(old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness power cut after restore before marker restores again then boots clean");

 /* 5e. Power loss partway through the backup write leaves a partial backup
  * that boot ignores because the old target is still valid. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_partial_write_path=PERSIST_UPDATE_PREV_PATH;fs.cut_partial_len=120;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&find(PERSIST_UPDATE_PREV_PATH)->len==120);
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness power cut partway through backup write boots old target unchanged");

 /* 5f. Power loss partway through the temp payload write leaves a partial
  * temp file; boot removes it and boots the old target unchanged. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_partial_write_path=TARGET_TEMP_PATH;fs.cut_partial_len=120;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(TARGET_TEMP_PATH)&&find(TARGET_TEMP_PATH)->len==120);
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness power cut partway through temp payload write boots old target unchanged");

 /* 5h. Power loss after the temp payload is verified but before the rename
  * into the target starts. Boot removes temp and boots old target unchanged. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_before_rename_target=1;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(TARGET_TEMP_PATH)&&payload_is(TARGET_TEMP_PATH,payload_a,sizeof payload_a));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness power cut after temp verify before rename boots old target unchanged");

 /* 5i. Power loss after the backup file is fully written but before its
  * read-back verify runs leaves a valid backup and old target unchanged. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_partial_write_path=PERSIST_UPDATE_PREV_PATH;fs.cut_partial_len=4096;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: fault harness power cut after backup write before read-back verify boots old target unchanged");

 /* 5j. Power loss after the temp payload is fully written but before its
  * read-back verify runs leaves temp; boot removes it and boots old target. */
 reset_fs();before_len=snapshot_target(before);
 fs.cut_partial_write_path=TARGET_TEMP_PATH;fs.cut_partial_len=4096;
 assert(apply_with_cut(&io,0)==1);
 assert(cut_fired);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(find(TARGET_TEMP_PATH)&&payload_is(TARGET_TEMP_PATH,payload_a,sizeof payload_a));
 assert(find(PERSIST_UPDATE_PREV_PATH)&&payload_is(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_OLD_UNCHANGED);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness power cut after temp write before read-back verify boots old target unchanged");

 /* 5g. Power loss partway through the boot restore temp write leaves the
  * target corrupt and PREV.BIN valid; the next boot retries and restores. */
 reset_fs();before_len=snapshot_target(before);
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+13]^=0x44;
 put_record_raw(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 fs.cut_partial_write_path=TARGET_TEMP_PATH;fs.cut_partial_len=120;
 enum persist_update_status retry_st=PU_IO_ERROR;
 assert(boot_with_cut(&io,&retry_st)==1);
 assert(cut_fired);
 assert(boot_returned_checkpoint==0);
 assert(!record_valid(TARGET_PATH));
 assert(find(TARGET_TEMP_PATH)&&find(TARGET_TEMP_PATH)->len==120);
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness power cut partway through restore write retries and restores PREV");

 /* 5k. Power loss after the restore temp record verifies but before the
  * restore rename runs leaves target corrupt and PREV valid; next boot
  * retries and restores PREV. */
 reset_fs();before_len=snapshot_target(before);
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+15]^=0x55;
 put_record_raw(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 fs.cut_before_rename_target=1;
 enum persist_update_status before_restore_st=PU_IO_ERROR;
 assert(boot_with_cut(&io,&before_restore_st)==1);
 assert(cut_fired);
 assert(boot_returned_checkpoint==0);
 assert(!record_valid(TARGET_PATH));
 assert(find(TARGET_TEMP_PATH)&&payload_is(TARGET_TEMP_PATH,old_target,sizeof old_target));
 assert(boot_after_fault(&io,before,before_len,payload_a,sizeof payload_a)==OUT_RESTORED_PREV);
 assert(payload_is(TARGET_PATH,old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: fault harness power cut after restore temp verify before restore rename restores PREV");

 puts("PASS: fault harness proves staged writes, temp rename, read-back faults, and power cuts end in boot-handled states");
 return 0;
}
