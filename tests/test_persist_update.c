#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "persist_update.h"
#include "update_manifest.h"

enum { MAX_FILES=8, MAX_FILE=(SIGNED_UPDATE_PAYLOAD_LIMIT+128u) };
struct file { char path[128]; unsigned char data[MAX_FILE]; size_t len; int used; };
struct fake {
 struct file files[MAX_FILES];
 const char *short_path;
 size_t short_bytes;
 const char *readback_flip_path;
 size_t readback_flip_offset;
 unsigned readback_flips;
 int fail_replace;
 unsigned reads,writes,replaces;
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
static void reset_fs(void){
 memset(&fs,0,sizeof fs);
 put_raw("EFI/BOOT/BOOTX64.EFI",old_target,sizeof old_target);
}
static int fake_read(void*ctx,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct fake*f=ctx;f->reads++;
 struct file*file=find(path);
 if(!file)return 0;
 if(file->len>cap)return -2;
 if(file->len)memcpy(buf,file->data,file->len);
 if(f->readback_flips&&f->readback_flip_path&&!strcmp(f->readback_flip_path,path)){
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
static int fake_replace(void*ctx,const char*path,const unsigned char*buf,size_t len){
 struct fake*f=ctx;f->replaces++;
 if(f->fail_replace)return 0;
 return fake_write(ctx,path,buf,len);
}
static int fake_free(void*ctx,uint64_t*out){(void)ctx;*out=16u*1024u*1024u;return 1;}

static void make_payload(unsigned char*out,unsigned char seed){
 for(unsigned i=0;i<256;i++)out[i]=(unsigned char)(seed+i*3u);
}
static void check_header(const char*path,const unsigned char*payload,size_t len){
 struct file*f=find(path);assert(f);
 assert(f->len==PERSIST_UPDATE_HEADER_SIZE+len);
 assert(!memcmp(f->data,PERSIST_UPDATE_MAGIC,8));
 assert(((uint32_t)f->data[8]|(uint32_t)f->data[9]<<8|(uint32_t)f->data[10]<<16|
         (uint32_t)f->data[11]<<24)==PERSIST_UPDATE_VERSION);
 assert(((uint32_t)f->data[12]|(uint32_t)f->data[13]<<8|(uint32_t)f->data[14]<<16|
         (uint32_t)f->data[15]<<24)==len);
 unsigned char digest[32];update_sha256(payload,len,digest);
 assert(!memcmp(f->data+16,digest,32));
 assert(!memcmp(f->data+PERSIST_UPDATE_HEADER_SIZE,payload,len));
}
static int target_is(const unsigned char*expected,size_t len){
 struct file*f=find("EFI/BOOT/BOOTX64.EFI");
 return f&&f->len==len&&!memcmp(f->data,expected,len);
}
static void reset_io(struct signed_update_io*io){
 memset(&fs,0,sizeof fs);reset_fs();
 io->ctx=&fs;io->read_file=fake_read;io->write_file=fake_write;
 io->replace_file=fake_replace;io->free_bytes=fake_free;
}

int main(void){
 struct signed_update_io io;
 make_payload(payload_a,7);make_payload(payload_b,99);
 memset(old_target,0xA5,sizeof old_target);

 /* Good write, read-back check, and apply to the old target. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 size_t verified=0;
 assert(persist_update_verify(&io,PERSIST_UPDATE_STAGING_PATH,workspace,sizeof workspace,&verified)==PU_OK);
 assert(verified==sizeof payload_a);
 assert(target_is(old_target,sizeof old_target));
 size_t applied=0;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,&applied)==PU_APPLIED);
 assert(applied==sizeof payload_a);
 assert(target_is(payload_a,sizeof payload_a));
 assert(fs.replaces==1);
 puts("PASS: persistent update good write, read-back compare, and apply");

 /* Short write refuses without changing the old target or marking applied. */
 reset_io(&io);
 fs.short_path=PERSIST_UPDATE_STAGING_PATH;fs.short_bytes=100;
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_SHORT_WRITE);
 assert(strstr(persist_update_status_text(PU_SHORT_WRITE),"SHORT")!=0);
 assert(find(PERSIST_UPDATE_STAGING_PATH)->len==100);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 puts("PASS: persistent update short write refused and old target unchanged");

 /* A corrupted middle byte fails the checksum and leaves the old target. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->data[PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a/2]^=1;
 assert(persist_update_verify(&io,PERSIST_UPDATE_STAGING_PATH,workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_BAD_CHECKSUM);
 assert(strstr(persist_update_status_text(PU_BAD_CHECKSUM),"CHECKSUM")!=0);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 puts("PASS: persistent update corrupted middle byte refused, old blob kept");

 /* A read-back mismatch is refused before any apply. */
 reset_io(&io);
 fs.readback_flip_path=PERSIST_UPDATE_STAGING_PATH;fs.readback_flip_offset=8;fs.readback_flips=1;
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_READBACK_MISMATCH);
 assert(strstr(persist_update_status_text(PU_READBACK_MISMATCH),"READ-BACK")!=0);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 puts("PASS: persistent update read-back differs refused before apply");

 /* A length over the payload limit is refused before any write. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,
                             SIGNED_UPDATE_PAYLOAD_LIMIT+1u,workspace,sizeof workspace)==PU_TOO_LARGE);
 assert(strstr(persist_update_status_text(PU_TOO_LARGE),"OVER LIMIT")!=0);
 assert(fs.writes==0&&!find(PERSIST_UPDATE_STAGING_PATH));
 unsigned char huge_header[PERSIST_UPDATE_HEADER_SIZE];
 memset(huge_header,0,sizeof huge_header);
 memcpy(huge_header,PERSIST_UPDATE_MAGIC,8);
 huge_header[8]=PERSIST_UPDATE_VERSION;
 huge_header[12]=(unsigned char)((SIGNED_UPDATE_PAYLOAD_LIMIT+1u)&0xFF);
 huge_header[13]=(unsigned char)(((SIGNED_UPDATE_PAYLOAD_LIMIT+1u)>>8)&0xFF);
 huge_header[14]=(unsigned char)(((SIGNED_UPDATE_PAYLOAD_LIMIT+1u)>>16)&0xFF);
 huge_header[15]=(unsigned char)(((SIGNED_UPDATE_PAYLOAD_LIMIT+1u)>>24)&0xFF);
 put_raw(PERSIST_UPDATE_STAGING_PATH,huge_header,sizeof huge_header);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_TOO_LARGE);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 puts("PASS: persistent update over-limit length refused with old target unchanged");

 /* A truncated leftover from an earlier run is rejected, never applied. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->len=20;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(strstr(persist_update_status_text(PU_TRUNCATED),"TRUNCATED")!=0);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 find(PERSIST_UPDATE_STAGING_PATH)->len=PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a-10;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_TRUNCATED);
 assert(target_is(old_target,sizeof old_target));
 assert(fs.replaces==0);
 puts("PASS: persistent update truncated leftover rejected, not applied");

 /* A second run over the same staging and target paths reuses the file,
  * overwriting it from the start instead of appending a second record. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a);
 assert(find(PERSIST_UPDATE_STAGING_PATH)->len==PERSIST_UPDATE_HEADER_SIZE+sizeof payload_a);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(target_is(payload_a,sizeof payload_a));
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(find("EFI/BOOT/BOOTX64.EFI")->len==sizeof payload_a);
 assert(target_is(payload_a,sizeof payload_a));
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b,
                             workspace,sizeof workspace)==PU_OK);
 check_header(PERSIST_UPDATE_STAGING_PATH,payload_b,sizeof payload_b);
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_APPLIED);
 assert(find("EFI/BOOT/BOOTX64.EFI")->len==sizeof payload_b);
 assert(target_is(payload_b,sizeof payload_b));
 puts("PASS: persistent update second run overwrites without appending");

 /* A failed target replacement never reports applied and keeps the old blob. */
 reset_io(&io);
 assert(persist_update_write(&io,PERSIST_UPDATE_STAGING_PATH,payload_a,sizeof payload_a,
                             workspace,sizeof workspace)==PU_OK);
 fs.fail_replace=1;
 assert(persist_update_apply(&io,PERSIST_UPDATE_STAGING_PATH,"EFI/BOOT/BOOTX64.EFI",
                             workspace,sizeof workspace,0)==PU_SHORT_WRITE);
 assert(target_is(old_target,sizeof old_target));
 puts("PASS: persistent update failed target write refused, old blob kept");

 puts("PASS: persistent staged update header length and SHA-256 checksum, read-back compare, refusal text, old blob preservation, and resumable overwrite");
 return 0;
}
