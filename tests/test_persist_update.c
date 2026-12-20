#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "persist_update.h"
#include "update_manifest.h"

enum { MAX_FILES=16, MAX_FILE=(SIGNED_UPDATE_PAYLOAD_LIMIT+128u) };
#define TARGET_PATH "EFI/BOOT/BOOTX64.EFI"
#define TARGET_TEMP_PATH "EFI/BOOT/BOOTX64.EFI.TMP"
struct file { char path[128]; unsigned char data[MAX_FILE]; size_t len; int used; };
struct fake {
 struct file files[MAX_FILES];
 const char *short_path;
 size_t short_bytes;
 const char *readback_flip_path;
 size_t readback_flip_offset;
 unsigned readback_flips;
 unsigned readback_flip_min_renames;
 int fail_rename;
 int fail_list;
 const char *fail_delete_path;
 unsigned reads,writes,renames,deletes;
};
static struct fake fs;
static unsigned char old_target[256];
static unsigned char payload_a[256],payload_b[256];
static unsigned char workspace[PERSIST_UPDATE_WORKSPACE_SIZE];

static struct file*find(const char*path){
 for(unsigned i=0;i<MAX_FILES;i++)if(fs.files[i].used&&!strcmp(fs.files[i].path,path))
  return &fs.files[i];
 return 0;
}
static void put_raw(const char*path,const unsigned char*data,size_t len){
 assert(len<=MAX_FILE);
 struct file*f=find(path);
 if(!f){for(unsigned i=0;i<MAX_FILES;i++)if(!fs.files[i].used){f=&fs.files[i];break;}}
 assert(f);memset(f,0,sizeof *f);strcpy(f->path,path);
 if(len)memcpy(f->data,data,len);
 f->len=len;f->used=1;
}
static void put_record_version(const char*path,const unsigned char*payload,size_t len,uint32_t version){
 assert(len<=SIGNED_UPDATE_PAYLOAD_LIMIT);
 unsigned char digest[32];update_sha256(payload,len,digest);
 struct file*f=find(path);
 if(!f){for(unsigned i=0;i<MAX_FILES;i++)if(!fs.files[i].used){f=&fs.files[i];break;}}
 assert(f);memset(f,0,sizeof *f);strcpy(f->path,path);
 memcpy(f->data,PERSIST_UPDATE_MAGIC,8);
 f->data[8]=(unsigned char)version;f->data[9]=(unsigned char)(version>>8);
 f->data[10]=(unsigned char)(version>>16);f->data[11]=(unsigned char)(version>>24);
 f->data[12]=(unsigned char)len;f->data[13]=(unsigned char)(len>>8);
 f->data[14]=(unsigned char)(len>>16);f->data[15]=(unsigned char)(len>>24);
 memcpy(f->data+16,digest,32);
 memcpy(f->data+PERSIST_UPDATE_HEADER_SIZE,payload,len);
 f->len=PERSIST_UPDATE_HEADER_SIZE+len;f->used=1;
}
static void put_record_raw(const char*path,const unsigned char*payload,size_t len){
 put_record_version(path,payload,len,PERSIST_UPDATE_LEGACY_VERSION);
}
static void reset_fs(void){
 memset(&fs,0,sizeof fs);
 put_raw(TARGET_PATH,old_target,sizeof old_target);
}
static int fake_read(void*ctx,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct fake*f=ctx;f->reads++;
 struct file*file=find(path);
 if(!file)return 0;
 if(file->len>cap)return -2;
 if(file->len)memcpy(buf,file->data,file->len);
 if(f->readback_flips&&f->readback_flip_path&&!strcmp(f->readback_flip_path,path)&&
    f->renames>=f->readback_flip_min_renames){
  assert(f->readback_flip_offset<file->len);
  buf[f->readback_flip_offset]^=0x40;
  f->readback_flips--;
 }
 *got=file->len;
 return 1;
}
static int fake_write(void*ctx,const char*path,const unsigned char*buf,size_t len){
 struct fake*f=ctx;f->writes++;
 assert(len<=MAX_FILE);
 struct file*file=find(path);
 if(!file){for(unsigned i=0;i<MAX_FILES;i++)if(!f->files[i].used){file=&f->files[i];break;}}
 assert(file);memset(file,0,sizeof *file);strcpy(file->path,path);file->used=1;
 size_t n=len;
 int short_write=f->short_path&&!strcmp(f->short_path,path)&&f->short_bytes<len;
 if(short_write)n=f->short_bytes;
 if(n)memcpy(file->data,buf,n);
 file->len=n;
 if(short_write)return 0;
 return 1;
}
static int fake_rename(void*ctx,const char*from,const char*to){
 struct fake*f=ctx;f->renames++;
 if(f->fail_rename)return 0;
 struct file*src=find(from);
 if(!src)return 0;
 if(src==find(to)&&!strcmp(from,to))return 1;
 struct file*dst=find(to);
 if(!dst){for(unsigned i=0;i<MAX_FILES;i++)if(!f->files[i].used){dst=&f->files[i];break;}}
 assert(dst);
 size_t len=src->len;unsigned char data[MAX_FILE];memcpy(data,src->data,len);
 src->used=0;
 memset(dst,0,sizeof *dst);strcpy(dst->path,to);
 memcpy(dst->data,data,len);dst->len=len;dst->used=1;
 return 1;
}
static int fake_delete(void*ctx,const char*path){
 struct fake*f=ctx;f->deletes++;
 if(f->fail_delete_path&&!strcmp(f->fail_delete_path,path))return 0;
 struct file*file=find(path);
 if(file)file->used=0;
 return 1;
}
static int fake_list(void*ctx,const char*path,void(*visit)(void*,const char*),void*visit_ctx){
 struct fake*f=ctx;
 if(!f||!path||!visit||f->fail_list)return 0;
 size_t n=strlen(path);
 if(n&&path[n-1]=='/')n--;
 for(unsigned i=0;i<MAX_FILES;i++){
  struct file*file=&f->files[i];
  if(!file->used)continue;
  if(strncmp(file->path,path,n)||file->path[n]!='/')continue;
  const char*name=file->path+n+1;
  if(!*name||strchr(name,'/'))continue;
  visit(visit_ctx,name);
 }
 return 1;
}
static int fake_free(void*ctx,uint64_t*out){(void)ctx;*out=16u*1024u*1024u;return 1;}

static void make_payload(unsigned char*out,unsigned char seed){
 for(unsigned i=0;i<256;i++)out[i]=(unsigned char)(seed+i*3u);
}
static void check_header(const char*path,const unsigned char*payload,size_t len){
 struct file*f=find(path);assert(f);
 assert(f->len==PERSIST_UPDATE_HEADER_SIZE+len);
 assert(!memcmp(f->data,PERSIST_UPDATE_MAGIC,8));
 uint32_t version=(uint32_t)f->data[8]|(uint32_t)f->data[9]<<8|(uint32_t)f->data[10]<<16|
                  (uint32_t)f->data[11]<<24;
 assert(version==PERSIST_UPDATE_VERSION||version==PERSIST_UPDATE_LEGACY_VERSION);
 assert(((uint32_t)f->data[12]|(uint32_t)f->data[13]<<8|(uint32_t)f->data[14]<<16|
         (uint32_t)f->data[15]<<24)==len);
 unsigned char digest[32];update_sha256(payload,len,digest);
 assert(!memcmp(f->data+16,digest,32));
 assert(!memcmp(f->data+PERSIST_UPDATE_HEADER_SIZE,payload,len));
}
static uint32_t le32_at(const unsigned char*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void check_marker(const unsigned char*payload,size_t len){
 struct file*f=find(PERSIST_UPDATE_MARKER_PATH);
 assert(f);
 assert(f->len==PERSIST_UPDATE_MARKER_SIZE);
 assert(!memcmp(f->data,PERSIST_UPDATE_MARKER_MAGIC,8));
 assert(le32_at(f->data+8)==PERSIST_UPDATE_MARKER_VERSION);
 unsigned char digest[32];update_sha256(payload,len,digest);
 assert(!memcmp(f->data+12,digest,32));
}
static void put_rollback_request_version(const unsigned char*payload,size_t len,
 uint32_t request_version,uint32_t named_version){
 unsigned char digest[32];update_sha256(payload,len,digest);
 struct file*f=find(PERSIST_UPDATE_ROLLBACK_PATH);
 if(!f){for(unsigned i=0;i<MAX_FILES;i++)if(!fs.files[i].used){f=&fs.files[i];break;}}
 assert(f);memset(f,0,sizeof *f);strcpy(f->path,PERSIST_UPDATE_ROLLBACK_PATH);
 memcpy(f->data,PERSIST_UPDATE_ROLLBACK_MAGIC,8);
 f->data[8]=(unsigned char)request_version;f->data[9]=(unsigned char)(request_version>>8);
 f->data[10]=(unsigned char)(request_version>>16);f->data[11]=(unsigned char)(request_version>>24);
 f->data[12]=(unsigned char)named_version;f->data[13]=(unsigned char)(named_version>>8);
 f->data[14]=(unsigned char)(named_version>>16);f->data[15]=(unsigned char)(named_version>>24);
 memcpy(f->data+16,digest,32);
 f->len=PERSIST_UPDATE_ROLLBACK_HEADER_SIZE;f->used=1;
}
static void put_rollback_request(const unsigned char*payload,size_t len){
 put_rollback_request_version(payload,len,PERSIST_UPDATE_ROLLBACK_VERSION,PERSIST_UPDATE_VERSION);
}
static void put_marker(const unsigned char*payload,size_t len){
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 memset(marker,0,sizeof marker);
 memcpy(marker,PERSIST_UPDATE_MARKER_MAGIC,8);
 marker[8]=1;
 update_sha256(payload,len,marker+12);
 put_raw(PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker);
}
static int raw_file_is(const char*path,const unsigned char*expected,size_t len){
 struct file*f=find(path);
 return f&&f->len==len&&!memcmp(f->data,expected,len);
}
static int target_raw_is(const unsigned char*expected,size_t len){
 return raw_file_is(TARGET_PATH,expected,len);
}
static int target_record_is(const unsigned char*payload,size_t len){
 struct file*f=find(TARGET_PATH);
 if(!f||f->len!=PERSIST_UPDATE_HEADER_SIZE+len)return 0;
 check_header(TARGET_PATH,payload,len);
 return 1;
}
static void reset_io(struct signed_update_io*io){
 memset(&fs,0,sizeof fs);reset_fs();
 io->ctx=&fs;io->read_file=fake_read;io->write_file=fake_write;
 io->replace_file=0;io->free_bytes=fake_free;
 io->rename_file=fake_rename;io->delete_file=fake_delete;io->list_dir=fake_list;
 io->store_state=0;io->io_failure_reason=0;
}
struct log_capture { char text[1024]; size_t len; };
static void log_capture_emit(void*ctx,const char*text){
 struct log_capture*c=ctx;size_t n=strlen(text);
 if(n>=sizeof c->text-c->len)n=sizeof c->text-1-c->len;
 memcpy(c->text+c->len,text,n);c->len+=n;c->text[c->len]=0;
}
static void expect_log_hash(const struct persist_update_boot_entry*e,
 const unsigned char*payload,size_t len){
 unsigned char digest[32];update_sha256(payload,len,digest);
 assert(!memcmp(e->payload_hash,digest,8));
}
static void expect_log_zero_hash(const struct persist_update_boot_entry*e){
 for(unsigned i=0;i<8;i++)assert(e->payload_hash[i]==0);
}
static void put_le32_bytes(unsigned char*p,uint32_t v){
 p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);
 p[2]=(unsigned char)(v>>16);p[3]=(unsigned char)(v>>24);
}
static void put_boot_log_slots(uint32_t first_seq,uint32_t count,enum persist_update_status code){
 unsigned char image[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(image,0,sizeof image);
 assert(count<=PERSIST_UPDATE_BOOT_LOG_SLOTS);
 for(uint32_t i=0;i<count;i++){
  unsigned char*slot=image+i*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;
  memcpy(slot,PERSIST_UPDATE_BOOT_LOG_MAGIC,8);
  put_le32_bytes(slot+8,PERSIST_UPDATE_BOOT_LOG_VERSION);
  put_le32_bytes(slot+12,first_seq+i);
  put_le32_bytes(slot+16,(uint32_t)code);
  put_le32_bytes(slot+PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET,i+1u);
  uint32_t h=2166136261u;
  for(size_t j=0;j<PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE;j++){
   h^=slot[j];h*=16777619u;
  }
  put_le32_bytes(slot+28,h);
 }
 put_raw(PERSIST_UPDATE_BOOT_LOG_PATH,image,sizeof image);
}
static void expect_report(const char*expected){
 struct file*f=find(PERSIST_UPDATE_BOOT_REPORT_PATH);
 assert(f);
 size_t len=strlen(expected);
 assert(f->len==len);
 assert(!memcmp(f->data,expected,len));
 assert(f->len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 assert(!find(PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH));
}
static void expect_report_contains(const char*needle){
 struct file*f=find(PERSIST_UPDATE_BOOT_REPORT_PATH);
 assert(f&&f->len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 char text[PERSIST_UPDATE_BOOT_REPORT_CAP+1u];
 memcpy(text,f->data,f->len);text[f->len]=0;
 assert(strstr(text,needle)!=0);
}
static void expect_report_omits(const char*needle){
 struct file*f=find(PERSIST_UPDATE_BOOT_REPORT_PATH);
 assert(f&&f->len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
 char text[PERSIST_UPDATE_BOOT_REPORT_CAP+1u];
 memcpy(text,f->data,f->len);text[f->len]=0;
 assert(strstr(text,needle)==0);
}

int main(void){
 struct signed_update_io io;
 make_payload(payload_a,7);make_payload(payload_b,99);
 memset(old_target,0xA5,sizeof old_target);

 /* Good write, read-back check, backup, and apply to the old target. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 size_t verified=0;
 assert(persist_update_verify(&io,PERSIST_UPDATE_STAGING_PATH,workspace,sizeof workspace,&verified)==PU_OK);
 assert(verified==sizeof payload_a);
 assert(target_raw_is(old_target,sizeof old_target));
 size_t applied=0;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,&applied)==PU_APPLIED);
 assert(applied==sizeof payload_a);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_marker(payload_a,sizeof payload_a);
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 assert(fs.renames==1);
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: persistent update good write, read-back compare, and apply");

 /* Short write refuses without changing the old target or marking applied. */
 reset_io(&io);
 fs.short_path=PERSIST_UPDATE_STAGING_PATH;fs.short_bytes=100;
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_SHORT_WRITE);
 assert(strstr(persist_update_status_text(PU_SHORT_WRITE),"SHORT")!=0);
 assert(find(PERSIST_UPDATE_STAGING_PATH)->len==100);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 puts("PASS: persistent update short write refused and old target unchanged");

 /* A corrupted middle byte fails the checksum and leaves the old target. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a/2]^=1;
 assert(persist_update_verify(&io,PERSIST_UPDATE_STAGING_PATH,workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(strstr(persist_update_status_text(PU_BAD_CHECKSUM),"CHECKSUM")!=0);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 puts("PASS: persistent update corrupted middle byte refused, old blob kept");

 /* Read-back mismatch during staging write refuses before apply. */
 reset_io(&io);
 fs.readback_flip_path=PERSIST_UPDATE_STAGING_PATH;fs.readback_flip_offset=8;fs.readback_flips=1;
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_READBACK_MISMATCH);
 assert(strstr(persist_update_status_text(PU_READBACK_MISMATCH),"READ-BACK")!=0);
 assert(fs.writes==1);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 puts("PASS: persistent update read-back differs refused before apply");

 /* Over-limit staged length refuses with old target unchanged. */
 reset_io(&io);
 unsigned char huge_header[PERSIST_UPDATE_HEADER_SIZE];memset(huge_header,0,sizeof huge_header);
 memcpy(huge_header,PERSIST_UPDATE_MAGIC,8);
 huge_header[8]=PERSIST_UPDATE_VERSION;
 uint32_t over=SIGNED_UPDATE_PAYLOAD_LIMIT+1u;
 huge_header[12]=(unsigned char)over;huge_header[13]=(unsigned char)(over>>8);
 huge_header[14]=(unsigned char)(over>>16);huge_header[15]=(unsigned char)(over>>24);
 put_raw(PERSIST_UPDATE_STAGING_PATH,huge_header,sizeof huge_header);
 size_t applied_over=99;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,&applied_over)==PU_TOO_LARGE);
 assert(applied_over==0);
 assert(strstr(persist_update_status_text(PU_TOO_LARGE),"OVER LIMIT")!=0);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 puts("PASS: persistent update over-limit length refused with old target unchanged");

 /* Truncated leftovers are rejected and nothing is applied. */
 reset_io(&io);
 unsigned char short_header[20];memset(short_header,0,sizeof short_header);
 memcpy(short_header,PERSIST_UPDATE_MAGIC,8);
 put_raw(PERSIST_UPDATE_STAGING_PATH,short_header,sizeof short_header);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(strstr(persist_update_status_text(PU_TRUNCATED),"TRUNCATED")!=0);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->len=PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a-10;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(fs.renames==0);
 puts("PASS: persistent update truncated leftover rejected, not applied");

 /* A second run over the same staging and target paths reuses the files,
  * overwriting from the start instead of appending a second record. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 assert(find(PERSIST_UPDATE_STAGING_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(find(TARGET_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a);
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(find(TARGET_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_b);
 assert(target_record_is(payload_b,sizeof payload_b));
 puts("PASS: persistent update second run overwrites without appending");

 /* A failed target rename never reports applied, cleans temp, and keeps old blob. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 fs.fail_rename=1;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: persistent update failed target write refused, old blob kept");

 /* New case 1: interrupted apply stops before rename; old target boots and temp is cleaned. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 fs.short_path=TARGET_TEMP_PATH;fs.short_bytes=100;
 size_t interrupted_len=77;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,&interrupted_len)==PU_SHORT_WRITE);
 assert(interrupted_len==0);
 assert(fs.renames==0);
 assert(target_record_is(old_target,sizeof old_target));
 assert(!find(TARGET_TEMP_PATH));
 size_t boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&boot_len)==PU_OK);
 assert(boot_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: persistent update interrupted apply keeps old target and cleans temp file");

 /* New case 2: target corrupted after a good apply; boot restores PREV.BIN. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 struct file*applied_target=find(TARGET_PATH);assert(applied_target);
 applied_target->data[PERSIST_UPDATE_HEADER_SIZE+10]^=0x55;
 find(PERSIST_UPDATE_MARKER_PATH)->used=0;
 size_t restored_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&restored_len)==PU_RESTORED_PREV);
 assert(restored_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 assert(strstr(persist_update_status_text(PU_RESTORED_PREV),"RESTORED")!=0);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: persistent update target corruption restores PREV with PU_RESTORED_PREV");

 /* New case 3: target and PREV.BIN both corrupted; PU_NO_BACKUP leaves target untouched. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 struct file*corrupt_target=find(TARGET_PATH);assert(corrupt_target);
 struct file*corrupt_prev=find(PERSIST_UPDATE_PREV_PATH);assert(corrupt_prev);
 corrupt_target->data[PERSIST_UPDATE_HEADER_SIZE+7]^=0x11;
 corrupt_prev->data[PERSIST_UPDATE_HEADER_SIZE+9]^=0x22;
 find(PERSIST_UPDATE_MARKER_PATH)->used=0;
 unsigned char target_before[PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a];
 size_t target_before_len=corrupt_target->len;
 memcpy(target_before,corrupt_target->data,target_before_len);
 size_t no_backup_len=99;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&no_backup_len)==PU_NO_BACKUP);
 assert(no_backup_len==0);
 assert(find(TARGET_PATH)->len==target_before_len);
 assert(!memcmp(find(TARGET_PATH)->data,target_before,target_before_len));
 assert(strstr(persist_update_status_text(PU_NO_BACKUP),"NO VERIFIED BACKUP")!=0);
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: persistent update corrupt target and backup reports PU_NO_BACKUP without touching target");

 /* New case 4: second apply over a restored target replaces one backup record
  * and one target payload, without appending. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+3]^=0x33;
 find(PERSIST_UPDATE_MARKER_PATH)->used=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_RESTORED_PREV);
 assert(target_record_is(old_target,sizeof old_target));
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b);
 assert(find(PERSIST_UPDATE_STAGING_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_b);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(target_record_is(payload_b,sizeof payload_b));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof old_target);
 assert(find(TARGET_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_b);
 puts("PASS: persistent update second apply over restored target replaces one backup record and one target payload");

 /* New case 5: backup write verifies, then new payload checksum fails; apply
  * refuses and old target and backup both stay unchanged. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a/2]^=0x44;
 fs.writes=0;
 size_t failed_len=55;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,&failed_len)==PU_BAD_CHECKSUM);
 assert(failed_len==0);
 assert(fs.writes==1);
 assert(fs.renames==0);
 assert(target_record_is(old_target,sizeof old_target));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof old_target);
 assert(!find(TARGET_TEMP_PATH));
 puts("PASS: persistent update backup verified then new payload checksum fails leaves target and backup unchanged");

 /* Completion marker 1: marker is written only after target read-back verify. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 fs.readback_flip_path=TARGET_PATH;
 fs.readback_flip_offset=PERSIST_UPDATE_HEADER_SIZE+2;
 fs.readback_flips=1;
 fs.readback_flip_min_renames=1;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(!find(PERSIST_UPDATE_MARKER_PATH));
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 puts("PASS: persistent update marker written only after target read-back verify");

 /* Completion marker 2: valid target version 2 with no marker restores PREV. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 check_marker(payload_a,sizeof payload_a);
 find(PERSIST_UPDATE_MARKER_PATH)->used=0;
 size_t missing_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&missing_boot_len)==PU_RESTORED_PREV);
 assert(missing_boot_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: persistent update missing marker restores PREV with PU_RESTORED_PREV");

 /* Completion marker 3: torn or partial marker counts as no marker. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 find(PERSIST_UPDATE_MARKER_PATH)->len=PERSIST_UPDATE_MARKER_SIZE-1;
 size_t torn_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&torn_boot_len)==PU_RESTORED_PREV);
 assert(torn_boot_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: persistent update torn marker restores PREV with PU_RESTORED_PREV");

 /* Completion marker 4: older version 1 record with no marker boots normally. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 put_record_version(PERSIST_UPDATE_PREV_PATH,payload_b,sizeof payload_b,PERSIST_UPDATE_VERSION);
 size_t legacy_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&legacy_boot_len)==PU_OK);
 assert(legacy_boot_len==sizeof old_target);
 assert(find(TARGET_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof old_target);
 assert(le32_at(find(TARGET_PATH)->data+8)==PERSIST_UPDATE_LEGACY_VERSION);
 assert(!memcmp(find(TARGET_PATH)->data+PERSIST_UPDATE_HEADER_SIZE,old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_MARKER_PATH));
 puts("PASS: persistent update old format record without marker boots normally");

 /* Completion marker 5: marker with wrong target checksum reports a state mismatch. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 check_marker(payload_a,sizeof payload_a);
 find(PERSIST_UPDATE_MARKER_PATH)->data[12]^=0x01;
 unsigned char wrong_marker[PERSIST_UPDATE_MARKER_SIZE];
 memcpy(wrong_marker,find(PERSIST_UPDATE_MARKER_PATH)->data,sizeof wrong_marker);
 size_t wrong_marker_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&wrong_marker_len)==PU_STATE_MISMATCH);
 assert(wrong_marker_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(raw_file_is(PERSIST_UPDATE_MARKER_PATH,wrong_marker,sizeof wrong_marker));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 assert(strstr(persist_update_status_text(PU_STATE_MISMATCH),"MISMATCH")!=0);
 puts("PASS: persistent update marker with wrong target checksum reports PU_STATE_MISMATCH");

 /* Completion marker 6: after a restore, the next boot does not restore again. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 find(TARGET_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+5]^=0x66;
 find(PERSIST_UPDATE_MARKER_PATH)->used=0;
 size_t restore_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&restore_boot_len)==PU_RESTORED_PREV);
 assert(restore_boot_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 size_t clean_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&clean_boot_len)==PU_OK);
 assert(clean_boot_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 puts("PASS: persistent update restored target does not restore PREV again on next boot");

 /* Rollback request 1: good rollback restores PREV.BIN with PU_ROLLED_BACK. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 size_t rolled_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rolled_len)==PU_ROLLED_BACK);
 assert(rolled_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 check_marker(old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLED_BACK),"ROLLBACK")!=0);
 puts("PASS: persistent update good rollback restores PREV with PU_ROLLED_BACK");

 /* Rollback request 2: no PREV.BIN refusal leaves target and marker untouched. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 find(PERSIST_UPDATE_PREV_PATH)->used=0;
 put_rollback_request(old_target,sizeof old_target);
 size_t rollback_no_backup_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rollback_no_backup_len)==PU_ROLLBACK_NO_BACKUP);
 assert(rollback_no_backup_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_marker(payload_a,sizeof payload_a);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLBACK_NO_BACKUP),"NO PREVIOUS BACKUP")!=0);
 puts("PASS: persistent update rollback without backup refused with PU_ROLLBACK_NO_BACKUP");

 /* Rollback request 3: backup payload does not match the request checksum. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(payload_b,sizeof payload_b);
 size_t rollback_mismatch_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rollback_mismatch_len)==PU_ROLLBACK_BACKUP_MISMATCH);
 assert(rollback_mismatch_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 check_marker(payload_a,sizeof payload_a);
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLBACK_BACKUP_MISMATCH),"DOES NOT MATCH")!=0);
 puts("PASS: persistent update rollback backup checksum mismatch refused with PU_ROLLBACK_BACKUP_MISMATCH");

 /* Rollback request 4: torn request is refused and deleted. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 find(PERSIST_UPDATE_ROLLBACK_PATH)->len=20;
 size_t rollback_torn_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rollback_torn_len)==PU_ROLLBACK_BAD_REQUEST);
 assert(rollback_torn_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 check_marker(payload_a,sizeof payload_a);
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLBACK_BAD_REQUEST),"MALFORMED")!=0);
 puts("PASS: persistent update torn rollback request refused with PU_ROLLBACK_BAD_REQUEST");

 /* Rollback request 5: request older than the record format it names. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request_version(old_target,sizeof old_target,
                              PERSIST_UPDATE_LEGACY_VERSION,PERSIST_UPDATE_VERSION);
 size_t rollback_old_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rollback_old_len)==PU_ROLLBACK_OLD_FORMAT);
 assert(rollback_old_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 check_marker(payload_a,sizeof payload_a);
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLBACK_OLD_FORMAT),"OLDER")!=0);
 puts("PASS: persistent update rollback request older than named record format refused with PU_ROLLBACK_OLD_FORMAT");

 /* Rollback request 6: request naming the current target is refused separately. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(payload_a,sizeof payload_a);
 size_t rollback_current_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&rollback_current_len)==PU_ROLLBACK_CURRENT);
 assert(rollback_current_len==0);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 check_marker(payload_a,sizeof payload_a);
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(strstr(persist_update_status_text(PU_ROLLBACK_CURRENT),"CURRENT TARGET")!=0);
 puts("PASS: persistent update rollback naming current target refused with PU_ROLLBACK_CURRENT");

 /* Rollback request 7: rollback followed by a clean PU_OK boot. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_ROLLED_BACK);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 size_t after_rollback_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&after_rollback_len)==PU_OK);
 assert(after_rollback_len==sizeof old_target);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 puts("PASS: persistent update rollback then next boot returns PU_OK");

 /* Rollback request 8: after rollback and clean boot, no backup remains. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_ROLLED_BACK);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(target_record_is(old_target,sizeof old_target));
 put_rollback_request(old_target,sizeof old_target);
 size_t after_clean_rollback_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&after_clean_rollback_len)==PU_ROLLBACK_NO_BACKUP);
 assert(after_clean_rollback_len==0);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 puts("PASS: persistent update rollback after rolled-back boot with no backup refused");

 /* Boot log 1: first boot writes one fixed slot with the reported code and hash prefix. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 size_t first_boot_len=0;
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,&first_boot_len)==PU_OK);
 assert(first_boot_len==sizeof old_target);
 struct file*first_log=find(PERSIST_UPDATE_BOOT_LOG_PATH);
 assert(first_log);
 assert(first_log->len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(!find(PERSIST_UPDATE_BOOT_LOG_TEMP_PATH));
 struct persist_update_boot_entry log_entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                               workspace,sizeof workspace);
 assert(log_count==1);
 assert(log_entries[0].sequence==1);
 assert(log_entries[0].code==PU_OK);
 expect_log_hash(&log_entries[0],old_target,sizeof old_target);
 puts("PASS: persistent update boot log first boot writes one slot");

 /* Boot log 2: three boots keep three slots in order and preserve older slot bytes. */
 reset_io(&io);
 put_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_NO_BACKUP);
 unsigned char first_slot_copy[PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE];
 memcpy(first_slot_copy,find(PERSIST_UPDATE_BOOT_LOG_PATH)->data,sizeof first_slot_copy);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 put_record_raw(TARGET_PATH,payload_a,sizeof payload_a);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 struct file*three_log=find(PERSIST_UPDATE_BOOT_LOG_PATH);
 assert(three_log);
 assert(three_log->len==PERSIST_UPDATE_BOOT_LOG_CAP);
 assert(!memcmp(three_log->data,first_slot_copy,sizeof first_slot_copy));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==3);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_NO_BACKUP);
 expect_log_zero_hash(&log_entries[0]);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_OK);
 expect_log_hash(&log_entries[1],old_target,sizeof old_target);
 assert(log_entries[2].sequence==3&&log_entries[2].code==PU_OK);
 expect_log_hash(&log_entries[2],payload_a,sizeof payload_a);
 puts("PASS: persistent update boot log three boots keep three slots in order");

 /* Boot log 3: ring wrap keeps the newest eight boots and drops the oldest. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 for(unsigned i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS+1u;i++)
  assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==PERSIST_UPDATE_BOOT_LOG_SLOTS);
 for(unsigned i=0;i<PERSIST_UPDATE_BOOT_LOG_SLOTS;i++){
  assert(log_entries[i].sequence==i+2u);
  assert(log_entries[i].code==PU_OK);
  expect_log_hash(&log_entries[i],old_target,sizeof old_target);
 }
 assert(find(PERSIST_UPDATE_BOOT_LOG_PATH)->len==PERSIST_UPDATE_BOOT_LOG_CAP);
 puts("PASS: persistent update boot log ring wrap keeps newest and drops oldest");

 /* Boot log 4: a torn slot is skipped and never hides the last good record. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 for(unsigned i=0;i<3;i++)
  assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 find(PERSIST_UPDATE_BOOT_LOG_PATH)->data[2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+20u]^=0x40u;
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[1].sequence==2);
 assert(log_entries[0].code==PU_OK&&log_entries[1].code==PU_OK);
 puts("PASS: persistent update boot log torn slot skipped, last good record kept");

 /* Boot log 5: a partial trailing slot is skipped on read. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 for(unsigned i=0;i<3;i++)
  assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 find(PERSIST_UPDATE_BOOT_LOG_PATH)->len=2u*PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE+100u;
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[1].sequence==2);
 puts("PASS: persistent update boot log partial trailing slot skipped");

 /* Boot log 6: a log full of garbage reads cleanly, dump is read-only, and boot reports unreadable with no history. */
 reset_io(&io);
 unsigned char garbage[PERSIST_UPDATE_BOOT_LOG_CAP];
 memset(garbage,0x5A,sizeof garbage);
 put_raw(PERSIST_UPDATE_BOOT_LOG_PATH,garbage,sizeof garbage);
 unsigned before_writes=fs.writes,before_deletes=fs.deletes,before_renames=fs.renames;
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==0);
 struct log_capture empty_capture={0};
 persist_update_boot_log_dump(&io,log_capture_emit,&empty_capture,workspace,sizeof workspace);
 assert(strstr(empty_capture.text,"no valid slots")!=0);
 assert(fs.writes==before_writes&&fs.deletes==before_deletes&&fs.renames==before_renames);
 assert(raw_file_is(PERSIST_UPDATE_BOOT_LOG_PATH,garbage,sizeof garbage));
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 assert(raw_file_is(PERSIST_UPDATE_BOOT_LOG_PATH,garbage,sizeof garbage));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==0);
 expect_report_contains("log=unreadable\n");
 expect_report_contains("history=0\n");
 expect_report_contains("log-slot=1 skipped (bad magic)\n");
 expect_report_contains("log-slot=8 skipped (bad magic)\n");
 puts("PASS: persistent update boot log full of garbage reads cleanly");

 /* Boot log 7: the log never grows past its fixed 4096-byte cap. */
 reset_io(&io);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 for(unsigned i=0;i<20;i++){
  assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
  struct file*cap_log=find(PERSIST_UPDATE_BOOT_LOG_PATH);
  assert(cap_log&&cap_log->len==PERSIST_UPDATE_BOOT_LOG_CAP);
 }
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==PERSIST_UPDATE_BOOT_LOG_SLOTS);
 assert(log_entries[0].sequence==13u&&log_entries[7].sequence==20u);
 puts("PASS: persistent update boot log never grows past its cap");

 /* Boot log 8: dump prints kept slots oldest to newest and changes no state. */
 reset_io(&io);
 put_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_NO_BACKUP);
 put_record_raw(TARGET_PATH,old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 put_record_raw(TARGET_PATH,payload_a,sizeof payload_a);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 unsigned char log_snapshot[PERSIST_UPDATE_BOOT_LOG_CAP];
 struct file*dump_log=find(PERSIST_UPDATE_BOOT_LOG_PATH);
 assert(dump_log&&dump_log->len==PERSIST_UPDATE_BOOT_LOG_CAP);
 memcpy(log_snapshot,dump_log->data,sizeof log_snapshot);
 before_writes=fs.writes;before_deletes=fs.deletes;before_renames=fs.renames;
 struct log_capture dump_capture={0};
 persist_update_boot_log_dump(&io,log_capture_emit,&dump_capture,workspace,sizeof workspace);
 assert(fs.writes==before_writes&&fs.deletes==before_deletes&&fs.renames==before_renames);
 assert(raw_file_is(PERSIST_UPDATE_BOOT_LOG_PATH,log_snapshot,sizeof log_snapshot));
 assert(target_record_is(payload_a,sizeof payload_a));
 char*p1=strstr(dump_capture.text,"seq=1 code=PU_NO_BACKUP hash=0000000000000000");
 char*p2=strstr(dump_capture.text,"seq=2 code=PU_OK hash=");
 char*p3=strstr(dump_capture.text,"seq=3 code=PU_OK hash=");
 assert(p1&&p2&&p3&&p1<p2&&p2<p3);
 puts("PASS: persistent update boot log dump prints slots oldest to newest without changing state");

 /* Boot log 9: failed apply logs PU_NO_BACKUP without touching the target. */
 reset_io(&io);
 put_raw(TARGET_PATH,old_target,sizeof old_target);
 put_record_raw(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 fs.short_path=PERSIST_UPDATE_PREV_PATH;fs.short_bytes=16;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(target_raw_is(old_target,sizeof old_target));
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_NO_BACKUP);
 assert(target_raw_is(old_target,sizeof old_target));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_KEPT_PREV_UNVERIFIED);
 expect_log_zero_hash(&log_entries[0]);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_NO_BACKUP);
 expect_log_zero_hash(&log_entries[1]);
 puts("PASS: persistent update failed apply logs PU_NO_BACKUP without touching target");

 /* Boot log 10: rollback and refusal outcomes are logged with the target hash. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_ROLLED_BACK);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_OK);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot(&io,TARGET_PATH,workspace,sizeof workspace,0)==PU_ROLLBACK_NO_BACKUP);
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==7);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_REMOVED_ORPHAN_PST);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_SC_KEPT_PREV_IN_USE);
 assert(log_entries[2].sequence==3&&log_entries[2].code==PU_ROLLED_BACK);
 assert(log_entries[3].sequence==4&&log_entries[3].code==PU_SC_REMOVED_PREV);
 assert(log_entries[4].sequence==5&&log_entries[4].code==PU_OK);
 assert(log_entries[5].sequence==6&&log_entries[5].code==PU_SC_REMOVED_REQUEST);
 assert(log_entries[6].sequence==7&&log_entries[6].code==PU_ROLLBACK_NO_BACKUP);
 for(unsigned i=0;i<7;i++)expect_log_hash(&log_entries[i],old_target,sizeof old_target);
 puts("PASS: persistent update boot log records rollback and refusal codes");

 /* Staging self-check 1: clean staging reports clean and logs no removal. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 assert(persist_update_staging_selfcheck(&io,TARGET_PATH,workspace,sizeof workspace)==PU_SC_CLEAN);
 assert(!find(PERSIST_UPDATE_BOOT_LOG_PATH));
 enum persist_update_status selfcheck_code=PU_IO_ERROR;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==1&&log_entries[0].sequence==1&&log_entries[0].code==PU_OK);
 expect_log_hash(&log_entries[0],old_target,sizeof old_target);
 puts("PASS: persistent staging self-check clean staging reports clean");

 /* Staging self-check 2: one leftover .TMP file is removed and logged. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 static const char tmp_name[]="VORAMNIA/STAGING/BOOTX64.EFI.TMP";
 put_raw(tmp_name,(const unsigned char*)"tmp",3);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_REMOVED_TMP);
 assert(!find(tmp_name));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_REMOVED_TMP);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_OK);
 expect_log_hash(&log_entries[0],old_target,sizeof old_target);
 expect_log_hash(&log_entries[1],old_target,sizeof old_target);
 puts("PASS: persistent staging self-check removes one leftover TMP");

 /* Staging self-check 3: orphaned .PST is removed when target and marker match. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(find(PERSIST_UPDATE_STAGING_PATH));
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_REMOVED_ORPHAN_PST);
 assert(!find(PERSIST_UPDATE_STAGING_PATH));
 check_marker(payload_a,sizeof payload_a);
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_REMOVED_ORPHAN_PST);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_OK);
 expect_log_hash(&log_entries[0],payload_a,sizeof payload_a);
 expect_log_hash(&log_entries[1],payload_a,sizeof payload_a);
 puts("PASS: persistent staging self-check removes orphaned PST after target and marker match");

 /* Staging self-check 4: PREV.BIN is kept and logged when target is unverified. */
 reset_io(&io);
 put_raw(TARGET_PATH,(const unsigned char*)"bad",3);
 put_raw(PERSIST_UPDATE_PREV_PATH,(const unsigned char*)"badprev",7);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_NO_BACKUP);
 assert(selfcheck_code==PU_SC_KEPT_PREV_UNVERIFIED);
 assert(raw_file_is(PERSIST_UPDATE_PREV_PATH,(const unsigned char*)"badprev",7));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_KEPT_PREV_UNVERIFIED);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_NO_BACKUP);
 expect_log_zero_hash(&log_entries[0]);
 expect_log_zero_hash(&log_entries[1]);
 puts("PASS: persistent staging self-check keeps PREV when target unverified");

 /* Staging self-check 5: unexpected and malformed files are left alone and logged. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 static const char unexpected_name[]="VORAMNIA/STAGING/NOTE.TXT";
 put_raw(unexpected_name,(const unsigned char*)"note",4);
 put_raw(PERSIST_UPDATE_STAGING_PATH,(const unsigned char*)"badpst",6);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_UNEXPECTED_FILE);
 assert(raw_file_is(unexpected_name,(const unsigned char*)"note",4));
 assert(raw_file_is(PERSIST_UPDATE_STAGING_PATH,(const unsigned char*)"badpst",6));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==3);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_UNEXPECTED_FILE);
 assert(!strcmp(log_entries[0].detail,"unexpected=BOOTX64.EFI.PST"));
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_SC_UNEXPECTED_FILE);
 assert(!strcmp(log_entries[1].detail,"unexpected=NOTE.TXT"));
 assert(log_entries[2].sequence==3&&log_entries[2].code==PU_OK);
 expect_report_contains("unexpected=BOOTX64.EFI.PST\n");
 expect_log_hash(&log_entries[0],old_target,sizeof old_target);
 expect_log_hash(&log_entries[1],old_target,sizeof old_target);
 expect_log_hash(&log_entries[2],old_target,sizeof old_target);
 puts("PASS: persistent staging self-check leaves unexpected file alone with code");

 /* Staging self-check 6: PREV used by rollback or restore is never deleted. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_ROLLED_BACK);
 assert(selfcheck_code==PU_SC_KEPT_PREV_IN_USE);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==3);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_REMOVED_ORPHAN_PST);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_SC_KEPT_PREV_IN_USE);
 assert(log_entries[2].sequence==3&&log_entries[2].code==PU_ROLLED_BACK);
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_RESTORED_PREV);
 assert(selfcheck_code==PU_SC_KEPT_PREV_IN_USE);
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 puts("PASS: persistent staging self-check never deletes a file needed in same boot");

 /* Staging self-check 7: two boots in a row are stable; second finds nothing. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_raw(PERSIST_UPDATE_STAGING_PATH,(const unsigned char*)"",0);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 put_raw(tmp_name,(const unsigned char*)"tmp",3);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_REMOVED_PREV);
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_STAGING_PATH));
 assert(!find(tmp_name));
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 assert(find(PERSIST_UPDATE_MARKER_PATH));
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(!find(PERSIST_UPDATE_PREV_PATH));
 assert(!find(PERSIST_UPDATE_STAGING_PATH));
 assert(!find(tmp_name));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==5);
 assert(log_entries[0].code==PU_SC_REMOVED_TMP);
 assert(log_entries[1].code==PU_SC_REMOVED_ORPHAN_PST);
 assert(log_entries[2].code==PU_SC_REMOVED_PREV);
 assert(log_entries[3].code==PU_OK);
 assert(log_entries[4].sequence==5&&log_entries[4].code==PU_OK);
 puts("PASS: persistent staging self-check two boots in a row stable");

 /* Staging self-check 8: delete failure logs code and stops later removals. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 put_raw(tmp_name,(const unsigned char*)"tmp",3);
 fs.fail_delete_path=tmp_name;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_DELETE_FAILED);
 assert(find(tmp_name));
 assert(find(PERSIST_UPDATE_STAGING_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_DELETE_FAILED);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_OK);
 puts("PASS: persistent staging self-check delete failure stops later removals");

 /* Staging self-check 9: directory scan failure logs code and leaves staging alone. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 put_raw(tmp_name,(const unsigned char*)"tmp",3);
 fs.fail_list=1;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_SCAN_FAILED);
 assert(find(tmp_name));
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_SC_SCAN_FAILED);
 assert(log_entries[1].sequence==2&&log_entries[1].code==PU_OK);
 puts("PASS: persistent staging self-check scan failure reports scan failed");

 /* Boot report 1: clean boot writes the full fixed plain-text layout. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=1\n"
               "status=PU_OK\n"
               "selfcheck=PU_SC_CLEAN\n"
               "history=1\n"
               "boot=1 record=1 status=PU_OK\n"
               "end\n");
 puts("PASS: persistent boot report clean boot writes full report");

 /* Boot report 2: history is oldest first and capped at eight lines. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 for(unsigned i=1;i<=9;i++){
  assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
  assert(selfcheck_code==PU_SC_CLEAN);
 }
 {
  char expected[512];size_t pos=0;
  pos+=(size_t)snprintf(expected+pos,sizeof expected-pos,
   "VORAMNIA BOOT REPORT\nformat=2\nboot=9\nrecord=9\nstatus=PU_OK\nselfcheck=PU_SC_CLEAN\nlog=wrapped\nhistory=8\n");
  for(unsigned s=2;s<=9;s++)
   pos+=(size_t)snprintf(expected+pos,sizeof expected-pos,"boot=%u record=%u status=PU_OK\n",s,s);
  snprintf(expected+pos,sizeof expected-pos,"end\n");
  expect_report(expected);
 }
 puts("PASS: persistent boot report history oldest first and capped at 8");

 /* Boot report 3: long history drops the oldest lines first to stay <= 512 bytes. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_raw(PERSIST_UPDATE_PREV_PATH,(const unsigned char*)"badprev",7);
 put_rollback_request(old_target,sizeof old_target);
 put_boot_log_slots(4000000000u,PERSIST_UPDATE_BOOT_LOG_SLOTS,PU_ROLLBACK_BACKUP_MISMATCH);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_ROLLBACK_BACKUP_MISMATCH);
 assert(selfcheck_code==PU_SC_KEPT_PREV_IN_USE);
 {
  struct file*rpt=find(PERSIST_UPDATE_BOOT_REPORT_PATH);
  assert(rpt&&rpt->len<=PERSIST_UPDATE_BOOT_REPORT_CAP);
  assert(!find(PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH));
  char text[PERSIST_UPDATE_BOOT_REPORT_CAP+1];
  memcpy(text,rpt->data,rpt->len);text[rpt->len]=0;
  assert(strstr(text,"boot=9\nrecord=4000000010\n")!=0);
  assert(strstr(text,"status=PU_ROLLBACK_BACKUP_MISMATCH\n")!=0);
  assert(strstr(text,"selfcheck=PU_SC_KEPT_PREV_IN_USE\n")!=0);
  assert(strstr(text,"history=6\n")!=0);
  assert(strstr(text,"record=4000000002 ")==0);
  assert(strstr(text,"record=4000000003 ")==0);
  assert(strstr(text,"boot=5 record=4000000004 status=PU_ROLLBACK_BACKUP_MISMATCH\n")!=0);
  assert(strstr(text,"boot=9 record=4000000010 status=PU_ROLLBACK_BACKUP_MISMATCH\nend\n")!=0);
  for(size_t i=0;i<rpt->len;i++)assert(rpt->data[i]==9||rpt->data[i]==10||
   (rpt->data[i]>=32&&rpt->data[i]<=126));
 }
 puts("PASS: persistent boot report long history drops oldest lines under cap");

 /* Boot report 4: a torn report is ignored and overwritten cleanly next boot. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 {
  unsigned char torn[600];
  memset(torn,0x7f,sizeof torn);
  put_raw(PERSIST_UPDATE_BOOT_REPORT_PATH,torn,sizeof torn);
 }
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=1\n"
               "status=PU_OK\n"
               "selfcheck=PU_SC_CLEAN\n"
               "history=1\n"
               "boot=1 record=1 status=PU_OK\n"
               "end\n");
 puts("PASS: persistent boot report torn report overwritten cleanly");

 /* Boot report 5: failed report write keeps old report and boot code. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 static const char old_report[]="OLD REPORT torn and stale\n";
 put_raw(PERSIST_UPDATE_BOOT_REPORT_PATH,(const unsigned char*)old_report,
         sizeof old_report-1u);
 fs.short_path=PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH;
 fs.short_bytes=32;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 assert(raw_file_is(PERSIST_UPDATE_BOOT_REPORT_PATH,(const unsigned char*)old_report,
                    sizeof old_report-1u));
 assert(!find(PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH));
 puts("PASS: persistent boot report failed write keeps old report and boot code");

 /* Boot report 6: report after rollback shows the rollback code. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
                             workspace,sizeof workspace,0)==PU_APPLIED);
 put_rollback_request(old_target,sizeof old_target);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_ROLLED_BACK);
 assert(selfcheck_code==PU_SC_KEPT_PREV_IN_USE);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=3\n"
               "status=PU_ROLLED_BACK\n"
               "selfcheck=PU_SC_KEPT_PREV_IN_USE\n"
               "history=3\n"
               "boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST\n"
               "boot=1 record=2 status=PU_SC_KEPT_PREV_IN_USE\n"
               "boot=1 record=3 status=PU_ROLLED_BACK\n"
               "end\n");
 puts("PASS: persistent boot report after rollback shows rollback code");

 /* Boot report 7: two boots in a row give the correct history. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=1\n"
               "status=PU_OK\n"
               "selfcheck=PU_SC_CLEAN\n"
               "history=1\n"
               "boot=1 record=1 status=PU_OK\n"
               "end\n");
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=2\n"
               "record=2\n"
               "status=PU_OK\n"
               "selfcheck=PU_SC_CLEAN\n"
               "history=2\n"
               "boot=1 record=1 status=PU_OK\n"
               "boot=2 record=2 status=PU_OK\n"
               "end\n");
 puts("PASS: persistent boot report two boots in a row correct history");

 /* Consistency 1: marker SHA wrong reports PU_STATE_MISMATCH and does not restore. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 find(PERSIST_UPDATE_MARKER_PATH)->data[12]^=0x01;
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 unsigned char bad_marker[PERSIST_UPDATE_MARKER_SIZE];
 memcpy(bad_marker,find(PERSIST_UPDATE_MARKER_PATH)->data,sizeof bad_marker);
 size_t mismatch_len=123;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,&mismatch_len,&selfcheck_code)==PU_STATE_MISMATCH);
 assert(mismatch_len==0);
 assert(selfcheck_code==PU_STATE_MISMATCH);
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(raw_file_is(PERSIST_UPDATE_MARKER_PATH,bad_marker,sizeof bad_marker));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 expect_report_contains("mismatch=APPLIED.MKR stale (target hash differs)\n");
 puts("PASS: persistent consistency marker hash wrong reports mismatch no restore");

 /* Consistency 2: PST payload SHA wrong reports mismatch and no apply. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_marker(old_target,sizeof old_target);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+5]^=0x01;
 unsigned char bad_pst[MAX_FILE];
 size_t bad_pst_len=find(PERSIST_UPDATE_STAGING_PATH)->len;
 memcpy(bad_pst,find(PERSIST_UPDATE_STAGING_PATH)->data,bad_pst_len);
 mismatch_len=456;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,&mismatch_len,&selfcheck_code)==PU_STATE_MISMATCH);
 assert(mismatch_len==0);
 assert(selfcheck_code==PU_STATE_MISMATCH);
 assert(target_record_is(old_target,sizeof old_target));
 assert(raw_file_is(PERSIST_UPDATE_STAGING_PATH,bad_pst,bad_pst_len));
 check_marker(old_target,sizeof old_target);
 assert(!find(TARGET_TEMP_PATH));
 expect_report_contains("mismatch=BOOTX64.EFI.PST stale (payload hash differs)\n");
 puts("PASS: persistent consistency PST payload hash wrong reports mismatch no apply");

 /* Consistency 3: missing target with a valid marker is mismatch, not restore. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 unsigned char marker_before[PERSIST_UPDATE_MARKER_SIZE];
 memcpy(marker_before,find(PERSIST_UPDATE_MARKER_PATH)->data,sizeof marker_before);
 find(TARGET_PATH)->used=0;
 mismatch_len=789;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,&mismatch_len,&selfcheck_code)==PU_STATE_MISMATCH);
 assert(mismatch_len==0);
 assert(selfcheck_code==PU_STATE_MISMATCH);
 assert(!find(TARGET_PATH));
 assert(raw_file_is(PERSIST_UPDATE_MARKER_PATH,marker_before,sizeof marker_before));
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 expect_report_contains("mismatch=APPLIED.MKR stale (target missing)\n");
 puts("PASS: persistent consistency missing target with marker reports mismatch");

 /* Consistency 4: a stale rollback request stays the existing bad-request code. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_rollback_request(payload_b,sizeof payload_b);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_ROLLBACK_BACKUP_MISMATCH);
 assert(selfcheck_code==PU_SC_KEPT_PREV_IN_USE);
 assert(!find(PERSIST_UPDATE_ROLLBACK_PATH));
 assert(target_record_is(payload_a,sizeof payload_a));
 check_marker(payload_a,sizeof payload_a);
 check_header(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target);
 expect_report_contains("status=PU_ROLLBACK_BACKUP_MISMATCH\n");
 expect_report_omits("mismatch=");
 puts("PASS: persistent consistency stale rollback request stays refusal not mismatch");

 /* Consistency 5: mismatch blocks staging self-check removals. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 put_record_version(PERSIST_UPDATE_PREV_PATH,old_target,sizeof old_target,PERSIST_UPDATE_VERSION);
 put_record_version(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_raw(tmp_name,(const unsigned char*)"tmp",3);
 find(PERSIST_UPDATE_MARKER_PATH)->data[12]^=0x01;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_STATE_MISMATCH);
 assert(selfcheck_code==PU_STATE_MISMATCH);
 assert(find(tmp_name));
 assert(find(PERSIST_UPDATE_STAGING_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(find(PERSIST_UPDATE_MARKER_PATH));
 assert(target_record_is(payload_a,sizeof payload_a));
 assert(persist_update_staging_selfcheck(&io,TARGET_PATH,workspace,sizeof workspace)==PU_STATE_MISMATCH);
 assert(find(tmp_name));
 assert(find(PERSIST_UPDATE_STAGING_PATH));
 assert(find(PERSIST_UPDATE_PREV_PATH));
 assert(find(PERSIST_UPDATE_MARKER_PATH));
 puts("PASS: persistent consistency mismatch blocks self-check removal");

 /* Consistency 6: mismatch detail is written to BOOT.LOG and BOOT.RPT. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 find(PERSIST_UPDATE_MARKER_PATH)->data[12]^=0x01;
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_STATE_MISMATCH);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=1\n"
               "status=PU_STATE_MISMATCH\n"
               "selfcheck=PU_STATE_MISMATCH\n"
               "mismatch=APPLIED.MKR stale (target hash differs)\n"
               "history=1\n"
               "boot=1 record=1 status=PU_STATE_MISMATCH\n"
               "end\n");
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==1);
 assert(log_entries[0].sequence==1&&log_entries[0].code==PU_STATE_MISMATCH);
 expect_log_hash(&log_entries[0],payload_a,sizeof payload_a);
 assert(!strcmp(log_entries[0].detail,"mismatch=APPLIED.MKR stale (target hash differs)"));
 struct log_capture mismatch_dump={0};
 persist_update_boot_log_dump(&io,log_capture_emit,&mismatch_dump,workspace,sizeof workspace);
 assert(strstr(mismatch_dump.text,"code=PU_STATE_MISMATCH")!=0);
 assert(strstr(mismatch_dump.text,"detail=mismatch=APPLIED.MKR stale (target hash differs)")!=0);
 struct file*mismatch_log=find(PERSIST_UPDATE_BOOT_LOG_PATH);
 assert(mismatch_log);
 const char*mismatch_detail="mismatch=APPLIED.MKR stale (target hash differs)";
 assert(!memcmp(mismatch_log->data+PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET,
                mismatch_detail,strlen(mismatch_detail)));
 puts("PASS: persistent consistency mismatch logged to boot log and boot report");

 /* Consistency 7: a clean set passes all four checks with no code change. */
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_REMOVED_ORPHAN_PST);
 assert(target_record_is(payload_a,sizeof payload_a));
 check_marker(payload_a,sizeof payload_a);
 expect_report_contains("status=PU_OK\n");
 expect_report_omits("mismatch=");
 log_count=persist_update_boot_log_read(&io,log_entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                        workspace,sizeof workspace);
 assert(log_count==2);
 assert(log_entries[0].code==PU_SC_REMOVED_ORPHAN_PST);
 assert(log_entries[1].code==PU_OK);
 assert(log_entries[0].detail[0]==0&&log_entries[1].detail[0]==0);
 reset_io(&io);
 put_record_version(TARGET_PATH,payload_a,sizeof payload_a,PERSIST_UPDATE_VERSION);
 put_marker(payload_a,sizeof payload_a);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_OK);
 assert(selfcheck_code==PU_SC_CLEAN);
 expect_report("VORAMNIA BOOT REPORT\n"
               "format=2\n"
               "boot=1\n"
               "record=1\n"
               "status=PU_OK\n"
               "selfcheck=PU_SC_CLEAN\n"
               "history=1\n"
               "boot=1 record=1 status=PU_OK\n"
               "end\n");
 puts("PASS: persistent consistency clean set passes all checks with no code change");

 /* Consistency 8: a legacy target with a marker present reports mismatch. */
 reset_io(&io);
 put_record_version(TARGET_PATH,old_target,sizeof old_target,PERSIST_UPDATE_LEGACY_VERSION);
 put_marker(old_target,sizeof old_target);
 assert(persist_update_boot_report(&io,TARGET_PATH,workspace,sizeof workspace,0,&selfcheck_code)==PU_STATE_MISMATCH);
 assert(selfcheck_code==PU_STATE_MISMATCH);
 assert(target_record_is(old_target,sizeof old_target));
 check_marker(old_target,sizeof old_target);
 expect_report_contains("mismatch=APPLIED.MKR stale (target version 1)\n");
 puts("PASS: persistent consistency legacy target with marker reports mismatch");

 puts("PASS: persistent staged update header length and SHA-256 checksum, crash-safe backup, completion marker, rollback request, temp rename, boot restore, refusal text, old blob preservation, resumable overwrite, crash-safe boot log ring, boot staging self-check, readable boot report, and cross-record consistency");
 return 0;
}
