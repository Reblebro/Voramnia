#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "mtools_update_io.h"
#include "persist_update.h"
#include "update_manifest.h"

/* Host-test only driver for the persistent update code against real FAT
 * images created by mkfs.vfat and accessed through GNU mtools. */
#define TARGET_PATH "VORAMNIA/INCOMING/BOOTX64.EFI"
#define TARGET_TEMP_PATH "VORAMNIA/INCOMING/BOOTX64.EFI.TMP"
#define PAYLOAD_LEN 256u
#define RECORD_LEN (PERSIST_UPDATE_HEADER_SIZE+PAYLOAD_LEN)

static struct mtools_update_io store;
static struct signed_update_io *io=&store.io;
static unsigned char workspace[PERSIST_UPDATE_WORKSPACE_SIZE];
static unsigned char old_payload[PAYLOAD_LEN];
static unsigned char new_payload[PAYLOAD_LEN];
static unsigned char next_payload[PAYLOAD_LEN];

static void make_payload(unsigned char *out,unsigned seed){
 for(size_t i=0;i<PAYLOAD_LEN;i++)out[i]=(unsigned char)(seed+i*3u+(i>>3));
}
static void must(int ok,const char *what){
 if(ok)return;
 printf("FAIL: %s\n",what);
 exit(1);
}
static void connect_image(const char *image,const char *tempdir){
 must(mtools_update_io_init(&store,image,tempdir),"open mtools FAT store");
}
static void emit_stdout(void *ctx,const char *text){
 (void)ctx;
 fputs(text,stdout);
}
static void put_le32(unsigned char *p,uint32_t v){
 p[0]=(unsigned char)(v&0xffu);p[1]=(unsigned char)((v>>8)&0xffu);
 p[2]=(unsigned char)((v>>16)&0xffu);p[3]=(unsigned char)((v>>24)&0xffu);
}
static uint32_t get_le32(const unsigned char *p){
 return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void sha256_hex(const unsigned char *data,size_t len,char out[65]){
 unsigned char digest[32];
 update_sha256(data,len,digest);
 static const char hex[]="0123456789abcdef";
 for(size_t i=0;i<32;i++){
  out[i*2u]=hex[digest[i]>>4];
  out[i*2u+1u]=hex[digest[i]&15u];
 }
 out[64]=0;
}
static void print_hash_line(const char *label,const unsigned char *data,size_t len){
 char hex[65];
 sha256_hex(data,len,hex);
 printf("%s=%s\n",label,hex);
}
static int read_file_ok(const char *path,unsigned char *buf,size_t cap,size_t *got){
 return io->read_file(io->ctx,path,buf,cap,got)==1;
}
static int file_absent(const char *path){
 unsigned char byte=0;size_t got=0;
 int r=io->read_file(io->ctx,path,&byte,1u,&got);
 return r==0;
}
static int verify_payload(const char *path,const unsigned char *payload,size_t len){
 size_t got=0;
 if(persist_update_verify(io,path,workspace,sizeof workspace,&got)!=PU_OK)return 0;
 if(got!=len)return 0;
 unsigned char digest[32];
 update_sha256(payload,len,digest);
 return !memcmp(workspace+16,digest,32)&&
        !memcmp(workspace+PERSIST_UPDATE_HEADER_SIZE,payload,len);
}
static int verify_marker(const unsigned char *payload,size_t len){
 unsigned char marker[PERSIST_UPDATE_MARKER_SIZE];
 size_t got=0;
 if(!read_file_ok(PERSIST_UPDATE_MARKER_PATH,marker,sizeof marker,&got))return 0;
 if(got!=sizeof marker)return 0;
 if(memcmp(marker,PERSIST_UPDATE_MARKER_MAGIC,8)!=0)return 0;
 if(get_le32(marker+8)!=PERSIST_UPDATE_MARKER_VERSION)return 0;
 unsigned char digest[32];
 update_sha256(payload,len,digest);
 return !memcmp(marker+12,digest,32);
}
static void build_rollback_request(unsigned char out[PERSIST_UPDATE_ROLLBACK_HEADER_SIZE],
 const unsigned char *payload,size_t len){
 memset(out,0,PERSIST_UPDATE_ROLLBACK_HEADER_SIZE);
 memcpy(out,PERSIST_UPDATE_ROLLBACK_MAGIC,8);
 put_le32(out+8,PERSIST_UPDATE_ROLLBACK_VERSION);
 put_le32(out+12,PERSIST_UPDATE_VERSION);
 update_sha256(payload,len,out+16);
}
static void print_report_and_check(const char *expected_status){
 unsigned char buf[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t got=0;
 must(read_file_ok(PERSIST_UPDATE_BOOT_REPORT_PATH,buf,sizeof buf,&got),"read BOOT.RPT");
 must(got<sizeof buf,"BOOT.RPT fits in buffer");
 buf[got]=0;
 printf("--- BOOT.RPT (%zu bytes) ---\n",got);
 fwrite(buf,1,got,stdout);
 if(!got||buf[got-1]!='\n')putchar('\n');
 printf("--- end BOOT.RPT ---\n");
 must(strstr((char*)buf,"format=2\n")!=0,"BOOT.RPT format=2");
 char needle[128];
 snprintf(needle,sizeof needle,"status=%s\n",expected_status);
 must(strstr((char*)buf,needle)!=0,"BOOT.RPT expected status");
}
static size_t print_log(void){
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=persist_update_boot_log_read(io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                           workspace,sizeof workspace);
 must(count>0,"BOOT.LOG parses at least one valid slot");
 unsigned char raw[PERSIST_UPDATE_BOOT_LOG_CAP+1024u];
 size_t raw_len=0;
 must(read_file_ok(PERSIST_UPDATE_BOOT_LOG_PATH,raw,sizeof raw,&raw_len),"read BOOT.LOG");
 must(raw_len>=PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE,"BOOT.LOG has one complete slot");
 must(memcmp(raw,PERSIST_UPDATE_BOOT_LOG_MAGIC,8)==0,"BOOT.LOG slot magic");
 uint32_t slot_version=get_le32(raw+8);
 printf("boot_log_parse=OK slots=%zu slot_format=%u\n",count,slot_version);
 printf("--- BOOT.LOG dump ---\n");
 persist_update_boot_log_dump(io,emit_stdout,0,workspace,sizeof workspace);
 printf("--- end BOOT.LOG dump ---\n");
 return count;
}

static int cmd_prepare(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 enum persist_update_status st=persist_update_write(io,PERSIST_UPDATE_STAGING_PATH,
  old_payload,PAYLOAD_LEN,workspace,sizeof workspace);
 must(st==PU_OK,"prepare stage old payload");
 size_t applied_len=0;
 st=persist_update_apply(io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,workspace,sizeof workspace,
                         &applied_len);
 must(st==PU_APPLIED,"prepare apply old payload");
 must(applied_len==PAYLOAD_LEN,"prepare applied length");
 size_t boot_len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 st=persist_update_boot_report(io,TARGET_PATH,workspace,sizeof workspace,&boot_len,&selfcheck);
 must(st==PU_OK,"prepare boot PU_OK");
 must(selfcheck==PU_SC_REMOVED_ORPHAN_PST,"prepare self-check removes orphan PST");
 must(verify_payload(TARGET_PATH,old_payload,PAYLOAD_LEN),"prepare target is OLD");
 must(verify_marker(old_payload,PAYLOAD_LEN),"prepare marker matches OLD");
 must(file_absent(PERSIST_UPDATE_STAGING_PATH),"prepare PST removed");
 printf("prepare=OK apply=PU_APPLIED boot=PU_OK selfcheck=PU_SC_REMOVED_ORPHAN_PST target=OLD\n");
 return 0;
}

static int cmd_stage_new(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 enum persist_update_status st=persist_update_write(io,PERSIST_UPDATE_STAGING_PATH,
  new_payload,PAYLOAD_LEN,workspace,sizeof workspace);
 must(st==PU_OK,"stage new payload");
 must(verify_payload(PERSIST_UPDATE_STAGING_PATH,new_payload,PAYLOAD_LEN),"staged new payload");
 printf("stage_new=PU_OK file=VORAMNIA/STAGING/BOOTX64.EFI.PST bytes=%u\n",RECORD_LEN);
 print_hash_line("staged_new_payload_sha256",new_payload,PAYLOAD_LEN);
 return 0;
}

static int cmd_dry_run(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 enum persist_update_status st=persist_update_dry_run(io,PERSIST_UPDATE_STAGING_PATH,
  TARGET_PATH,workspace,sizeof workspace,emit_stdout,0);
 return st==PU_OK?0:1;
}

static int cmd_apply_and_boot(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 must(verify_payload(TARGET_PATH,old_payload,PAYLOAD_LEN),"update starts from OLD target");
 size_t applied_len=0;
 enum persist_update_status st=persist_update_apply(io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
  workspace,sizeof workspace,&applied_len);
 must(st==PU_APPLIED,"apply returns PU_APPLIED");
 must(applied_len==PAYLOAD_LEN,"apply length is new payload length");
 must(verify_payload(PERSIST_UPDATE_STAGING_PATH,new_payload,PAYLOAD_LEN),
      "new BOOTX64.EFI.PST is present after apply");
 printf("apply=PU_APPLIED\n");
 printf("pst_after_apply=NEW file=VORAMNIA/STAGING/BOOTX64.EFI.PST bytes=%u\n",RECORD_LEN);
 print_hash_line("pst_new_payload_sha256",new_payload,PAYLOAD_LEN);
 size_t boot_len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 st=persist_update_boot_report(io,TARGET_PATH,workspace,sizeof workspace,&boot_len,&selfcheck);
 must(st==PU_OK,"boot returns PU_OK");
 must(selfcheck==PU_SC_REMOVED_PREV,"clean boot self-check removes orphan PST and PREV");
 must(verify_payload(TARGET_PATH,new_payload,PAYLOAD_LEN),"target is NEW");
 must(verify_marker(new_payload,PAYLOAD_LEN),"marker matches NEW");
 must(file_absent(PERSIST_UPDATE_STAGING_PATH),"clean self-check removes orphan PST");
 must(file_absent(PERSIST_UPDATE_PREV_PATH),"clean self-check removes PREV");
 printf("boot=PU_OK\n");
 printf("selfcheck=PU_SC_REMOVED_PREV\n");
 printf("target=NEW marker=MATCH\n");
 printf("pst_after_boot=REMOVED_ORPHAN\n");
 print_report_and_check("PU_OK");
 print_log();
 return 0;
}

static int cmd_rollback_on_same_volume(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 must(verify_payload(TARGET_PATH,new_payload,PAYLOAD_LEN),"rollback starts from row 3 NEW target");
 unsigned char before_record[RECORD_LEN];
 size_t before_len=0;
 must(read_file_ok(TARGET_PATH,before_record,sizeof before_record,&before_len),
      "read target record before rollback update");
 must(before_len==RECORD_LEN,"target record length before rollback update");
 enum persist_update_status st=persist_update_write(io,PERSIST_UPDATE_STAGING_PATH,
  next_payload,PAYLOAD_LEN,workspace,sizeof workspace);
 must(st==PU_OK,"stage next payload for rollback test");
 printf("stage_next=PU_OK file=VORAMNIA/STAGING/BOOTX64.EFI.PST bytes=%u\n",RECORD_LEN);
 size_t applied_len=0;
 st=persist_update_apply(io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,workspace,sizeof workspace,
                         &applied_len);
 must(st==PU_APPLIED,"second apply returns PU_APPLIED");
 must(verify_payload(PERSIST_UPDATE_PREV_PATH,new_payload,PAYLOAD_LEN),
      "PREV.BIN holds row 3 NEW payload");
 must(verify_payload(TARGET_PATH,next_payload,PAYLOAD_LEN),"target holds next payload");
 printf("apply=PU_APPLIED\n");
 printf("backup_payload=ROW3_TARGET\n");
 unsigned char request[PERSIST_UPDATE_ROLLBACK_HEADER_SIZE];
 build_rollback_request(request,new_payload,PAYLOAD_LEN);
 must(io->write_file(io->ctx,PERSIST_UPDATE_ROLLBACK_PATH,request,sizeof request),
      "write ROLLBACK.REQ");
 printf("rollback_request=WRITTEN target=ROW3_TARGET\n");
 size_t boot_len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 st=persist_update_boot_report(io,TARGET_PATH,workspace,sizeof workspace,&boot_len,&selfcheck);
 must(st==PU_ROLLED_BACK,"boot returns PU_ROLLED_BACK");
 must(selfcheck==PU_SC_KEPT_PREV_IN_USE,"rollback self-check keeps PREV in use");
 printf("boot=PU_ROLLED_BACK\n");
 printf("selfcheck=PU_SC_KEPT_PREV_IN_USE\n");
 unsigned char after_record[RECORD_LEN];
 size_t after_len=0;
 must(read_file_ok(TARGET_PATH,after_record,sizeof after_record,&after_len),
      "read restored target record");
 must(after_len==before_len&&!memcmp(before_record,after_record,after_len),
      "restored target matches row 3 record byte for byte");
 printf("target_restored=BYTE_IDENTICAL bytes=%zu\n",after_len);
 print_hash_line("restored_target_sha256",after_record,after_len);
 unsigned char prev_record[RECORD_LEN];
 size_t prev_len=0;
 must(read_file_ok(PERSIST_UPDATE_PREV_PATH,prev_record,sizeof prev_record,&prev_len),
      "read PREV.BIN record");
 must(prev_len==before_len&&!memcmp(before_record,prev_record,prev_len),
      "PREV.BIN matches restored target byte for byte");
 printf("prev_bin_matches_restored_target=BYTE_IDENTICAL bytes=%zu\n",prev_len);
 print_hash_line("prev_bin_sha256",prev_record,prev_len);
 must(verify_payload(TARGET_PATH,new_payload,PAYLOAD_LEN),"restored target payload is ROW3");
 must(verify_marker(new_payload,PAYLOAD_LEN),"marker matches restored ROW3 target");
 must(file_absent(PERSIST_UPDATE_ROLLBACK_PATH),"rollback request removed");
 must(file_absent(PERSIST_UPDATE_STAGING_PATH),"orphan PST removed");
 must(!file_absent(PERSIST_UPDATE_PREV_PATH),"PREV.BIN kept in use");
 printf("rollback_req=REMOVED pst=REMOVED prev_bin=PRESENT\n");
 print_report_and_check("PU_ROLLED_BACK");
 print_log();
 return 0;
}

static int cmd_apply_full(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 uint64_t free_bytes=0;
 must(io->free_bytes(io->ctx,&free_bytes),"read free bytes from FAT");
 printf("free_bytes=%llu\n",(unsigned long long)free_bytes);
 unsigned char before_record[RECORD_LEN];
 size_t before_len=0;
 must(read_file_ok(TARGET_PATH,before_record,sizeof before_record,&before_len),
      "read target record before full apply");
 must(before_len==RECORD_LEN,"target record length before full apply");
 size_t applied_len=0;
 enum persist_update_status st=persist_update_apply(io,PERSIST_UPDATE_STAGING_PATH,TARGET_PATH,
  workspace,sizeof workspace,&applied_len);
 must(st==PU_NO_SPACE,"apply on full FAT returns PU_NO_SPACE");
 printf("apply=PU_NO_SPACE\n");
 unsigned char after_record[RECORD_LEN];
 size_t after_len=0;
 must(read_file_ok(TARGET_PATH,after_record,sizeof after_record,&after_len),
      "read target record after full apply");
 must(after_len==before_len&&!memcmp(before_record,after_record,after_len),
      "full apply leaves target byte-identical");
 printf("target=BYTE_IDENTICAL bytes=%zu\n",after_len);
 print_hash_line("target_sha256",after_record,after_len);
 must(file_absent(TARGET_TEMP_PATH),"no target temp file left behind");
 must(file_absent(PERSIST_UPDATE_PREV_PATH),"no PREV.BIN left behind");
 must(verify_payload(PERSIST_UPDATE_STAGING_PATH,new_payload,PAYLOAD_LEN),"staged PST intact");
 must(verify_payload(TARGET_PATH,old_payload,PAYLOAD_LEN),"target still holds OLD payload");
 must(verify_marker(old_payload,PAYLOAD_LEN),"marker still matches OLD payload");
 printf("target_temp=ABSENT prev_bin=ABSENT marker=OLD PST=INTACT\n");
 return 0;
}

static int cmd_boot_unexpected(const char *image,const char *tempdir){
 connect_image(image,tempdir);
 must(verify_payload(TARGET_PATH,old_payload,PAYLOAD_LEN),"unexpected-file boot starts from OLD");
 size_t boot_len=0;
 enum persist_update_status selfcheck=PU_SC_CLEAN;
 enum persist_update_status st=persist_update_boot_report(io,TARGET_PATH,workspace,
  sizeof workspace,&boot_len,&selfcheck);
 must(st==PU_OK,"unexpected-file boot returns PU_OK");
 must(selfcheck==PU_SC_UNEXPECTED_FILE,"self-check returns PU_SC_UNEXPECTED_FILE");
 printf("boot=PU_OK\n");
 printf("selfcheck=PU_SC_UNEXPECTED_FILE\n");
 unsigned char report[PERSIST_UPDATE_BOOT_REPORT_CAP+1024u];
 size_t report_len=0;
 must(read_file_ok(PERSIST_UPDATE_BOOT_REPORT_PATH,report,sizeof report,&report_len),
      "read BOOT.RPT for unexpected file");
 must(report_len<sizeof report,"BOOT.RPT fits in buffer");
 report[report_len]=0;
 must(strstr((char*)report,"unexpected=EXTRA.TXT\n")!=0,
      "BOOT.RPT names unexpected file EXTRA.TXT");
 printf("selfcheck_named_file=EXTRA.TXT\n");
 print_report_and_check("PU_OK");
 struct persist_update_boot_entry entries[PERSIST_UPDATE_BOOT_LOG_SLOTS];
 size_t count=persist_update_boot_log_read(io,entries,PERSIST_UPDATE_BOOT_LOG_SLOTS,
                                           workspace,sizeof workspace);
 int log_named=0;
 for(size_t i=0;i<count;i++){
  if(entries[i].code==PU_SC_UNEXPECTED_FILE&&
     !strcmp(entries[i].detail,"unexpected=EXTRA.TXT"))log_named=1;
 }
 must(log_named,"BOOT.LOG slot detail names unexpected file EXTRA.TXT");
 print_log();
 unsigned char extra[64];
 size_t extra_len=0;
 must(read_file_ok("VORAMNIA/STAGING/EXTRA.TXT",extra,sizeof extra,&extra_len),
      "unexpected file is left alone");
 must(extra_len==6&&!memcmp(extra,"extra\n",6),"unexpected file bytes unchanged");
 printf("extra_file=LEFT_ALONE bytes=%zu\n",extra_len);
 return 0;
}

int main(int argc,char **argv){
 make_payload(old_payload,17u);
 make_payload(new_payload,43u);
 make_payload(next_payload,71u);
 if(argc!=4){
  fprintf(stderr,"usage: %s <prepare|stage-new|dry-run|apply-and-boot|rollback-on-same-volume|apply-full|boot-unexpected> <image> <tempdir>\n",argv[0]);
  return 2;
 }
 const char *cmd=argv[1],*image=argv[2],*tempdir=argv[3];
 if(!strcmp(cmd,"prepare"))return cmd_prepare(image,tempdir);
 if(!strcmp(cmd,"stage-new"))return cmd_stage_new(image,tempdir);
 if(!strcmp(cmd,"dry-run"))return cmd_dry_run(image,tempdir);
 if(!strcmp(cmd,"apply-and-boot"))return cmd_apply_and_boot(image,tempdir);
 if(!strcmp(cmd,"rollback-on-same-volume"))return cmd_rollback_on_same_volume(image,tempdir);
 if(!strcmp(cmd,"apply-full"))return cmd_apply_full(image,tempdir);
 if(!strcmp(cmd,"boot-unexpected"))return cmd_boot_unexpected(image,tempdir);
 fprintf(stderr,"unknown command: %s\n",cmd);
 return 2;
}
