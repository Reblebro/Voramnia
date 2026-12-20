#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "signed_update.h"
#include "update_manifest.h"
#include "monocypher-ed25519.h"

enum { MAX_FILES=24, MAX_FILE=512 };
struct file { char path[176]; unsigned char data[MAX_FILE]; size_t len; int used; };
struct fake {
 struct file files[MAX_FILES];
 uint64_t free_bytes;
 const char*tear_path;
 size_t tear_bytes;
 unsigned reads,writes;
};
static struct fake fs;
static const unsigned char der_prefix[12]={0x30,0x2a,0x30,0x05,0x06,0x03,0x2b,0x65,0x70,0x03,0x21,0x00};
static unsigned char factory_sk[64],factory_pk[32],owner_sk[64],owner_pk[32];

static struct file*find(const char*path){
 for(unsigned i=0;i<MAX_FILES;i++)if(fs.files[i].used&&!strcmp(fs.files[i].path,path))return &fs.files[i];
 return 0;
}
static void put_raw(const char*path,const unsigned char*data,size_t len){
 assert(len<=MAX_FILE);
 struct file*f=find(path);
 if(!f){for(unsigned i=0;i<MAX_FILES;i++)if(!fs.files[i].used){f=&fs.files[i];break;}}
 assert(f);
 memset(f,0,sizeof *f);strcpy(f->path,path);memcpy(f->data,data,len);f->len=len;f->used=1;
}
static void remove_file(const char*path){struct file*f=find(path);if(f)f->used=0;}
static int fake_read(void*c,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct fake*f=c;f->reads++;
 struct file*file=find(path);
 if(!file)return 0;
 if(file->len>cap)return -2;
 memcpy(buf,file->data,file->len);*got=file->len;return 1;
}
static int fake_write(void*c,const char*path,const unsigned char*buf,size_t len){
 struct fake*f=c;f->writes++;
 assert(len<=MAX_FILE);
 struct file*file=find(path);
 if(!file){for(unsigned i=0;i<MAX_FILES;i++)if(!f->files[i].used){file=&f->files[i];break;}}
 assert(file);memset(file,0,sizeof *file);strcpy(file->path,path);file->used=1;
 size_t n=f->tear_path&&!strcmp(f->tear_path,path)&&f->tear_bytes<len?f->tear_bytes:len;
 memcpy(file->data,buf,n);file->len=n;
 if(f->tear_path&&!strcmp(f->tear_path,path))return 0;
 return 1;
}
static int fake_free(void*c,uint64_t*out){*out=((struct fake*)c)->free_bytes;return 1;}

static void hex(const unsigned char in[32],char out[65]){
 static const char d[]="0123456789abcdef";
 for(unsigned i=0;i<32;i++){out[2*i]=d[in[i]>>4];out[2*i+1]=d[in[i]&15];}out[64]=0;
}
static void make_payload(unsigned char out[256],uint32_t tag,int valid_pe){
 memset(out,0,256);
 for(unsigned i=0;i<256;i++)out[i]=(unsigned char)(i*7+tag);
 if(valid_pe){
  memset(out,0,256);out[0]='M';out[1]='Z';
  out[60]=64;
  out[64]='P';out[65]='E';out[66]=0;out[67]=0;
  out[68]=0x64;out[69]=0x86;
  out[84]=112;
  out[88]=0x0b;out[89]=0x02;
  out[156]=10;
 }
 out[200]=(unsigned char)tag;out[201]=(unsigned char)(tag>>8);
}
static void put_der(const char*path,const unsigned char key[32]){
 unsigned char raw[44];memcpy(raw,der_prefix,12);memcpy(raw+12,key,32);put_raw(path,raw,44);
}
static void put_manifest(const char*dir,const unsigned char*payload,size_t len,uint32_t version,const unsigned char sk[64]){
 unsigned char manifest[48];memset(manifest,0,sizeof manifest);
 memcpy(manifest,"VORAUSB1",8);manifest[8]=(unsigned char)version;manifest[9]=(unsigned char)(version>>8);
 manifest[12]=(unsigned char)len;manifest[13]=(unsigned char)(len>>8);
 update_sha256(payload,len,manifest+16);
 unsigned char sig[64];crypto_ed25519_sign(sig,sk,manifest,48);
 char path[176];snprintf(path,sizeof path,"%s/manifest.bin",dir);put_raw(path,manifest,sizeof manifest);
 snprintf(path,sizeof path,"%s/manifest.sig",dir);put_raw(path,sig,sizeof sig);
 snprintf(path,sizeof path,"%s/BOOTX64.EFI",dir);put_raw(path,payload,len);
}
static void put_package(const char*dir,const unsigned char*payload,size_t len,uint32_t version,const unsigned char sk[64]){
 char path[176];snprintf(path,sizeof path,"%s/manifest.bin",dir);remove_file(path);
 snprintf(path,sizeof path,"%s/manifest.sig",dir);remove_file(path);
 put_manifest(dir,payload,len,version,sk);
}
static void setup_usb(void){
 memset(&fs,0,sizeof fs);fs.free_bytes=1024*1024;
 put_der("VORAMNIA/KEY.DER",factory_pk);
 put_der("VORAMNIA/OWNER.DER",owner_pk);
 unsigned char factory[256];make_payload(factory,10,1);
 put_raw("EFI/BOOT/BOOTX64.EFI",factory,sizeof factory);
 unsigned char digest[32];char sha[65];update_sha256(factory,sizeof factory,digest);hex(digest,sha);
 char dir[176];snprintf(dir,sizeof dir,"VORAMNIA/VERSIONS/%s",sha);
 put_manifest(dir,factory,sizeof factory,10,factory_sk);
 unsigned char marker[80];memset(marker,0,sizeof marker);
 memcpy(marker,"VORAMNIA-USB-1\n",15);memcpy(marker+15,sha,64);marker[79]='\n';
 put_raw("VORAMNIA/FACTORY.TXT",marker,sizeof marker);
}
static void incoming(const unsigned char*payload,size_t len,uint32_t version,const unsigned char sk[64]){
 put_package("VORAMNIA/INCOMING",payload,len,version,sk);
}
static int unchanged_active(const unsigned char*expected,size_t len){
 struct file*f=find("EFI/BOOT/BOOTX64.EFI");return f&&f->len==len&&!memcmp(f->data,expected,len);
}
int main(void){
 unsigned char seed[32]={0};
 memset(seed,1,32);crypto_ed25519_key_pair(factory_sk,factory_pk,seed);
 memset(seed,2,32);crypto_ed25519_key_pair(owner_sk,owner_pk,seed);
 setup_usb();
 struct signed_update_io io={&fs,fake_read,fake_write,fake_write,fake_free,0,0,0,0,0};
 static unsigned char workspace[SIGNED_UPDATE_WORKSPACE_SIZE];
 struct signed_update_report r;
 unsigned char factory[256];make_payload(factory,10,1);
 unsigned char marker[80];memcpy(marker,find("VORAMNIA/FACTORY.TXT")->data,80);
 unsigned char candidate[256];make_payload(candidate,11,1);
 incoming(candidate,sizeof candidate,11,owner_sk);
 fs.writes=0;fs.reads=0;
 signed_update_inspect(&io,workspace,sizeof workspace,&r);
 assert(r.status==SU_OK&&r.version==11&&r.active_version==10&&r.factory_version==10&&fs.writes==0);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED&&r.status==SU_STAGED);
 assert(unchanged_active(factory,sizeof factory));
 assert(!memcmp(find("VORAMNIA/FACTORY.TXT")->data,marker,80));
 unsigned char digest[32];char sha[65];update_sha256(candidate,sizeof candidate,digest);hex(digest,sha);
 char staged_path[176];snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",sha);
 assert(find(staged_path)&&find(staged_path)->len==sizeof candidate&&!memcmp(find(staged_path)->data,candidate,sizeof candidate));
 unsigned writes=fs.writes;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED&&fs.writes==writes);
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_APPLIED&&unchanged_active(candidate,sizeof candidate));
 assert(!memcmp(find("VORAMNIA/FACTORY.TXT")->data,marker,80));
 assert(signed_update_rollback(&io,workspace,sizeof workspace,&r)==SU_ROLLED_BACK&&unchanged_active(factory,sizeof factory));
 assert(!memcmp(find("VORAMNIA/FACTORY.TXT")->data,marker,80));

 /* Bad package cases leave the active and factory copies unchanged. */
 unsigned char bad_payload[256];make_payload(bad_payload,12,1);
 incoming(bad_payload,sizeof bad_payload,12,owner_sk);
 remove_file("VORAMNIA/INCOMING/manifest.sig");
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_UNSIGNED);
 incoming(bad_payload,sizeof bad_payload,12,owner_sk);
 struct file*sig=find("VORAMNIA/INCOMING/manifest.sig");sig->data[0]^=1;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_BAD_SIGNATURE);
 incoming(bad_payload,sizeof bad_payload,12,owner_sk);
 struct file*manifest=find("VORAMNIA/INCOMING/manifest.bin");manifest->data[0]^=1;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_INVALID_MANIFEST);
 incoming(bad_payload,sizeof bad_payload,12,owner_sk);
 find("VORAMNIA/INCOMING/BOOTX64.EFI")->data[7]^=1;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_BAD_HASH);
 incoming(bad_payload,sizeof bad_payload,12,owner_sk);
 remove_file("VORAMNIA/INCOMING/BOOTX64.EFI");
 unsigned char short_payload[255];memcpy(short_payload,bad_payload,255);
 put_raw("VORAMNIA/INCOMING/BOOTX64.EFI",short_payload,255);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_BAD_SIZE);
 unsigned char not_pe[256];make_payload(not_pe,12,0);
 incoming(not_pe,sizeof not_pe,12,owner_sk);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_NOT_PE);
 incoming(candidate,sizeof candidate,10,owner_sk);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_NOT_NEWER);
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_APPLIED);
 assert(unchanged_active(candidate,sizeof candidate));
 assert(signed_update_rollback(&io,workspace,sizeof workspace,&r)==SU_ROLLED_BACK);

 unsigned char later[256];make_payload(later,14,1);
 incoming(later,sizeof later,14,owner_sk);
 fs.free_bytes=100;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_NO_SPACE);
 update_sha256(later,sizeof later,digest);hex(digest,sha);
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",sha);
 assert(!find(staged_path)&&unchanged_active(factory,sizeof factory));
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_NOT_STAGED);
 fs.free_bytes=1024*1024;
 unsigned char saved=find("VORAMNIA/OWNER.DER")->data[0];
 find("VORAMNIA/OWNER.DER")->data[0]=0;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_BAD_KEY);
 find("VORAMNIA/OWNER.DER")->data[0]=saved;
 remove_file("VORAMNIA/FACTORY.TXT");
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_BAD_RECOVERY);
 put_raw("VORAMNIA/FACTORY.TXT",marker,80);

 /* A torn staging write is incomplete; a retry repairs it without touching
    the active build or the factory recovery package. */
 unsigned char staged_candidate[256];make_payload(staged_candidate,16,1);
 incoming(staged_candidate,sizeof staged_candidate,16,owner_sk);
 update_sha256(staged_candidate,sizeof staged_candidate,digest);hex(digest,sha);
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",sha);
 fs.tear_path=staged_path;fs.tear_bytes=100;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_IO_ERROR);
 assert(unchanged_active(factory,sizeof factory));
 assert(find(staged_path)&&find(staged_path)->len==100);
 fs.tear_path=0;
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED);
 assert(find(staged_path)&&find(staged_path)->len==sizeof staged_candidate&&!memcmp(find(staged_path)->data,staged_candidate,sizeof staged_candidate));
 /* A torn activation is recoverable by the same factory rollback path. */
 fs.tear_path="EFI/BOOT/BOOTX64.EFI";fs.tear_bytes=64;
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_IO_ERROR);
 struct file*active=find("EFI/BOOT/BOOTX64.EFI");assert(active&&active->len==64);
 fs.tear_path=0;
 assert(signed_update_rollback(&io,workspace,sizeof workspace,&r)==SU_ROLLED_BACK);
 assert(unchanged_active(factory,sizeof factory));
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED);
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_APPLIED);
 assert(unchanged_active(staged_candidate,sizeof staged_candidate));
 /* Tampering with a staged package is refused before activation. */
 unsigned char next[256];make_payload(next,17,1);
 incoming(next,sizeof next,17,owner_sk);
 update_sha256(next,sizeof next,digest);hex(digest,sha);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED);
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",sha);
 find(staged_path)->data[10]^=1;
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_BAD_HASH);
 assert(unchanged_active(staged_candidate,sizeof staged_candidate));
 assert(!memcmp(find("VORAMNIA/FACTORY.TXT")->data,marker,80));
 /* A validly signed bundle already in the incoming hash directory with the
    same version but a different payload must not satisfy stage. */
 unsigned char conflict[256];make_payload(conflict,18,1);
 incoming(conflict,sizeof conflict,18,owner_sk);
 update_sha256(conflict,sizeof conflict,digest);hex(digest,sha);
 snprintf(staged_path,sizeof staged_path,"VORAMNIA/VERSIONS/%s/BOOTX64.EFI",sha);
 char wrong_dir[176];snprintf(wrong_dir,sizeof wrong_dir,"VORAMNIA/VERSIONS/%s",sha);
 unsigned char wrong[256];make_payload(wrong,19,1);
 put_package(wrong_dir,wrong,sizeof wrong,18,owner_sk);
 assert(signed_update_stage(&io,workspace,sizeof workspace,&r)==SU_STAGED);
 assert(find(staged_path)&&find(staged_path)->len==sizeof conflict&&!memcmp(find(staged_path)->data,conflict,sizeof conflict));
 assert(signed_update_apply(&io,sha,workspace,sizeof workspace,&r)==SU_APPLIED);
 assert(unchanged_active(conflict,sizeof conflict));
 puts("PASS: signed USB update verifies VORAUSB1/Ed25519, refuses tamper/unsigned/size/hash/version/PE/space/key/recovery cases, stages without touching active or factory, applies on request, and recovers torn writes.");
}
