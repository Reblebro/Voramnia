#include "signed_update.h"
#include "persist_update.h"
#include "update_manifest.h"
#include "update_policy.h"
#include "monocypher-ed25519.h"

#define UPDATE_ACTIVE "EFI/BOOT/BOOTX64.EFI"
#define UPDATE_DIR "VORAMNIA"
#define UPDATE_KEY "VORAMNIA/KEY.DER"
#define UPDATE_OWNER "VORAMNIA/OWNER.DER"
#define UPDATE_FACTORY "VORAMNIA/FACTORY.TXT"
#define UPDATE_VERSIONS "VORAMNIA/VERSIONS"
#define UPDATE_INCOMING "VORAMNIA/INCOMING"
#define UPDATE_PATH_CAP 176u
#define UPDATE_HEADROOM 4096u
#define UPDATE_SERVICES (UPDATE_SERVICE(UPDATE_INSTALL)|UPDATE_SERVICE(UPDATE_ACTIVATE)|UPDATE_SERVICE(UPDATE_ROLLBACK))

struct package {
 uint32_t version,size;
 unsigned char sha[32],manifest[SIGNED_UPDATE_MANIFEST_SIZE],sig[SIGNED_UPDATE_SIGNATURE_SIZE];
 char sha_hex[65];
};

static const unsigned char der_prefix[12]={0x30,0x2a,0x30,0x05,0x06,0x03,0x2b,0x65,0x70,0x03,0x21,0x00};
static const unsigned char wire_magic[8]={'V','O','R','A','U','S','B','1'};
static const unsigned char factory_magic[14]={'V','O','R','A','M','N','I','A','-','U','S','B','-','1'};

static uint32_t le32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint16_t le16(const unsigned char*p){return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
static int equal(const unsigned char*a,const unsigned char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static int text_equal(const char*a,const char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static void copy_bytes(unsigned char*d,const unsigned char*s,size_t n){for(size_t i=0;i<n;i++)d[i]=s[i];}

static int join(char*out,size_t cap,const char*a,const char*b){
 size_t i=0,j=0;
 while(a[i]){if(i>=cap-1)return 0;out[i]=a[i];i++;}
 if(i&&out[i-1]!='/'){if(i>=cap-1)return 0;out[i++]='/';}
 while(b[j]){if(i>=cap-1)return 0;out[i++]=b[j++];}
 out[i]=0;return 1;
}
static void hex_encode(const unsigned char in[32],char out[65]){
 static const char digits[]="0123456789abcdef";
 for(unsigned i=0;i<32;i++){out[2*i]=digits[in[i]>>4];out[2*i+1]=digits[in[i]&15];}
 out[64]=0;
}
static int hex_digit(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;}
static int hex_sha(const char*s,unsigned char out[32]){
 if(!s)return 0;
 for(unsigned i=0;i<64;i++)if(hex_digit(s[i])<0)return 0;
 if(s[64])return 0;
 for(unsigned i=0;i<32;i++)out[i]=(unsigned char)((hex_digit(s[2*i])<<4)|hex_digit(s[2*i+1]));
 return 1;
}
int signed_update_validate_key(const unsigned char*p,size_t n){
 return p&&n==SIGNED_UPDATE_KEY_SIZE&&equal(p,der_prefix,sizeof der_prefix);
}
static int parse_der_key(const unsigned char*p,size_t n,unsigned char key[32]){
 if(!signed_update_validate_key(p,n))return 0;
 copy_bytes(key,p+sizeof der_prefix,32);return 1;
}
static int read_key(const struct signed_update_io*io,const char*path,unsigned char key[32]){
 unsigned char raw[SIGNED_UPDATE_KEY_SIZE+1];size_t n=0;
 int r=io->read_file(io->ctx,path,raw,sizeof raw,&n);
 if(r==0)return 0;
 if(r!=1||!parse_der_key(raw,n,key))return -1;
 return 1;
}
static int load_trusted(const struct signed_update_io*io,unsigned char key[32]){
 int r=read_key(io,UPDATE_OWNER,key);
 if(r!=0)return r==1?1:0;
 return read_key(io,UPDATE_KEY,key)==1;
}
static int load_factory_key(const struct signed_update_io*io,unsigned char key[32]){
 return read_key(io,UPDATE_KEY,key)==1;
}

static int valid_efi(const unsigned char*p,size_t n){
 if(!p||n<128||p[0]!='M'||p[1]!='Z')return 0;
 uint32_t pe=le32(p+60);
 if(pe<64||(size_t)pe+96>n)return 0;
 if(!equal(p+pe,(const unsigned char*)"PE\0\0",4))return 0;
 if(le16(p+pe+4)!=0x8664)return 0;
 if(le16(p+pe+20)<70)return 0;
 if(le16(p+pe+24)!=0x20b)return 0;
 if(le16(p+pe+24+68)!=10)return 0;
 return 1;
}
int signed_update_validate_efi(const unsigned char*p,size_t n){return valid_efi(p,n);}

static enum signed_update_status load_manifest(const struct signed_update_io*io,const char*dir,
                                               const unsigned char key[32],struct package*out){
 char path[UPDATE_PATH_CAP];size_t n=0;
 if(!join(path,sizeof path,dir,"manifest.bin"))return SU_INVALID_MANIFEST;
 unsigned char raw[SIGNED_UPDATE_MANIFEST_SIZE+1];
 int r=io->read_file(io->ctx,path,raw,sizeof raw,&n);
 if(r==0)return SU_ABSENT;
 if(r==-2)return SU_INVALID_MANIFEST;
 if(r<0)return SU_IO_ERROR;
 if(n!=SIGNED_UPDATE_MANIFEST_SIZE)return SU_INVALID_MANIFEST;
 if(!equal(raw,wire_magic,sizeof wire_magic))return SU_INVALID_MANIFEST;
 uint32_t version=le32(raw+8),size=le32(raw+12);
 if(!version||!size||size>SIGNED_UPDATE_PAYLOAD_LIMIT)return SU_INVALID_MANIFEST;
 int nonzero=0;for(unsigned i=0;i<32;i++)nonzero|=raw[16+i];
 if(!nonzero)return SU_INVALID_MANIFEST;
 copy_bytes(out->manifest,raw,sizeof out->manifest);
 out->version=version;out->size=size;copy_bytes(out->sha,raw+16,32);hex_encode(out->sha,out->sha_hex);
 if(!join(path,sizeof path,dir,"manifest.sig"))return SU_INVALID_MANIFEST;
 unsigned char sig[SIGNED_UPDATE_SIGNATURE_SIZE+1];n=0;
 r=io->read_file(io->ctx,path,sig,sizeof sig,&n);
 if(r==0||(r==1&&!n))return SU_UNSIGNED;
 if(r==-2)return SU_BAD_SIGNATURE;
 if(r<0)return SU_IO_ERROR;
 if(n!=SIGNED_UPDATE_SIGNATURE_SIZE)return SU_BAD_SIGNATURE;
 if(crypto_ed25519_check(sig,key,out->manifest,SIGNED_UPDATE_MANIFEST_SIZE)!=0)return SU_BAD_SIGNATURE;
 copy_bytes(out->sig,sig,sizeof out->sig);
 return SU_OK;
}

static enum signed_update_status load_payload(const struct signed_update_io*io,const char*dir,
                                              const struct package*p,unsigned char*workspace,size_t cap){
 char path[UPDATE_PATH_CAP];size_t n=0;
 if(!workspace||cap<SIGNED_UPDATE_WORKSPACE_SIZE)return SU_IO_ERROR;
 if(!join(path,sizeof path,dir,"BOOTX64.EFI"))return SU_IO_ERROR;
 int r=io->read_file(io->ctx,path,workspace,cap,&n);
 if(r==0||r==-2)return SU_BAD_SIZE;
 if(r<0)return SU_IO_ERROR;
 if(n>=8&&equal(workspace,(const unsigned char*)PERSIST_UPDATE_MAGIC,8)){
  if(n<PERSIST_UPDATE_HEADER_SIZE)return SU_BAD_SIZE;
  if(le32(workspace+8)!=PERSIST_UPDATE_VERSION)return SU_BAD_SIZE;
  uint32_t plen=le32(workspace+12);
  if(!plen||plen>SIGNED_UPDATE_PAYLOAD_LIMIT)return SU_BAD_SIZE;
  if(n!=PERSIST_UPDATE_HEADER_SIZE+(size_t)plen)return SU_BAD_SIZE;
  if(plen!=p->size)return SU_BAD_SIZE;
  unsigned char digest[32];update_sha256(workspace+PERSIST_UPDATE_HEADER_SIZE,plen,digest);
  if(!equal(digest,workspace+16,32)||!equal(digest,p->sha,32))return SU_BAD_HASH;
  if(!valid_efi(workspace+PERSIST_UPDATE_HEADER_SIZE,plen))return SU_NOT_PE;
  for(size_t i=0;i<plen;i++)workspace[i]=workspace[PERSIST_UPDATE_HEADER_SIZE+i];
  return SU_OK;
 }
 if(n!=p->size)return SU_BAD_SIZE;
 unsigned char digest[32];update_sha256(workspace,n,digest);
 if(!equal(digest,p->sha,32))return SU_BAD_HASH;
 if(!valid_efi(workspace,n))return SU_NOT_PE;
 return SU_OK;
}

static enum signed_update_status verify_bundle(const struct signed_update_io*io,const char*dir,
                                               const unsigned char key[32],unsigned char*workspace,size_t cap,
                                               struct package*out){
 enum signed_update_status st=load_manifest(io,dir,key,out);
 if(st!=SU_OK)return st;
 return load_payload(io,dir,out,workspace,cap);
}

int signed_update_parse_factory(const unsigned char*raw,size_t n,char sha[65]){
 if(!raw||!sha||n!=80)return 0;
 if(!equal(raw,factory_magic,sizeof factory_magic)||raw[14]!='\n'||raw[79]!='\n')return 0;
 for(unsigned i=0;i<64;i++){if(hex_digit((char)raw[15+i])<0)return 0;sha[i]=(char)raw[15+i];}
 sha[64]=0;
 return 1;
}
static int parse_factory(const unsigned char*raw,size_t n,char sha[65]){
 return signed_update_parse_factory(raw,n,sha);
}

static enum signed_update_status verify_factory(const struct signed_update_io*io,unsigned char*workspace,
                                                size_t cap,struct package*out){
 unsigned char raw[129];size_t n=0;char sha[65];char dir[UPDATE_PATH_CAP];
 int r=io->read_file(io->ctx,UPDATE_FACTORY,raw,sizeof raw,&n);
 if(r!=1||!parse_factory(raw,n,sha))return SU_BAD_RECOVERY;
 if(!join(dir,sizeof dir,UPDATE_VERSIONS,sha))return SU_BAD_RECOVERY;
 unsigned char key[32];
 if(!load_factory_key(io,key))return SU_BAD_RECOVERY;
 enum signed_update_status st=verify_bundle(io,dir,key,workspace,cap,out);
 if(st!=SU_OK)return st==SU_IO_ERROR?SU_IO_ERROR:SU_BAD_RECOVERY;
 char actual[65];hex_encode(out->sha,actual);
 if(!text_equal(actual,sha,64))return SU_BAD_RECOVERY;
 return SU_OK;
}

static enum signed_update_status identify_active(const struct signed_update_io*io,const unsigned char trusted[32],
                                                 unsigned char*workspace,size_t cap,uint32_t*version,char sha[65]){
 size_t n=0;int r=io->read_file(io->ctx,UPDATE_ACTIVE,workspace,cap,&n);
 if(r!=1||!n||n>SIGNED_UPDATE_PAYLOAD_LIMIT)return SU_UNKNOWN_ACTIVE;
 unsigned char digest[32];update_sha256(workspace,n,digest);hex_encode(digest,sha);
 char dir[UPDATE_PATH_CAP];if(!join(dir,sizeof dir,UPDATE_VERSIONS,sha))return SU_UNKNOWN_ACTIVE;
 unsigned char key[32];struct package pkg;int tried_factory=0;
 enum signed_update_status st=verify_bundle(io,dir,trusted,workspace,cap,&pkg);
 if(st==SU_OK){
  if(text_equal(pkg.sha_hex,sha,64)){*version=pkg.version;return SU_OK;}
  return SU_UNKNOWN_ACTIVE;
 }
 if(load_factory_key(io,key)&&equal(key,trusted,32))tried_factory=1;
 if(!tried_factory&&load_factory_key(io,key)){
  st=verify_bundle(io,dir,key,workspace,cap,&pkg);
  if(st==SU_OK){
   if(text_equal(pkg.sha_hex,sha,64)){*version=pkg.version;return SU_OK;}
   return SU_UNKNOWN_ACTIVE;
  }
 }
 char pin[UPDATE_PATH_CAP];if(join(pin,sizeof pin,dir,"PIN.DER")){
  unsigned char pinned[32];
  if(read_key(io,pin,pinned)==1){
   st=verify_bundle(io,dir,pinned,workspace,cap,&pkg);
   if(st==SU_OK){
    if(text_equal(pkg.sha_hex,sha,64)){*version=pkg.version;return SU_OK;}
    return SU_UNKNOWN_ACTIVE;
   }
  }
 }
 return SU_UNKNOWN_ACTIVE;
}

static void clear_report(struct signed_update_report*out,enum signed_update_status status){
 if(!out)return;
 out->status=status;out->version=out->active_version=out->factory_version=0;
 for(unsigned i=0;i<=64;i++)out->sha[i]=0;
}

static int version_dir(char*out,size_t cap,const char*sha){
 return join(out,cap,UPDATE_VERSIONS,sha);
}

static int enough_space(const struct signed_update_io*io,uint64_t needed,enum signed_update_status*status){
 uint64_t free=0;
 if(!io->free_bytes||!io->free_bytes(io->ctx,&free)){*status=SU_IO_ERROR;return 0;}
 if(free<needed){*status=SU_NO_SPACE;return 0;}
 return 1;
}

static int write_staged(const struct signed_update_io*io,const struct package*p,const unsigned char*payload){
 char dir[UPDATE_PATH_CAP],path[UPDATE_PATH_CAP];
 if(!version_dir(dir,sizeof dir,p->sha_hex))return 0;
 if(!join(path,sizeof path,dir,"BOOTX64.EFI")||!io->write_file(io->ctx,path,payload,p->size))return 0;
 if(!join(path,sizeof path,dir,"manifest.sig")||!io->write_file(io->ctx,path,p->sig,SIGNED_UPDATE_SIGNATURE_SIZE))return 0;
 if(!join(path,sizeof path,dir,"manifest.bin")||!io->write_file(io->ctx,path,p->manifest,SIGNED_UPDATE_MANIFEST_SIZE))return 0;
 return 1;
}

static int active_matches(const struct signed_update_io*io,unsigned char*workspace,size_t cap,const unsigned char expected[32]){
 size_t n=0;
 if(io->read_file(io->ctx,UPDATE_ACTIVE,workspace,cap,&n)!=1||!n||n>SIGNED_UPDATE_PAYLOAD_LIMIT)return 0;
 unsigned char actual[32];update_sha256(workspace,n,actual);
 return equal(actual,expected,32);
}

void signed_update_inspect(const struct signed_update_io*io,unsigned char*workspace,size_t cap,struct signed_update_report*out){
 if(!out)return;
 clear_report(out,SU_IO_ERROR);
 if(!io||!io->read_file||!workspace||cap<SIGNED_UPDATE_WORKSPACE_SIZE)return;
 unsigned char key[32];
 if(!load_trusted(io,key)){out->status=SU_BAD_KEY;return;}
 struct package factory;
 enum signed_update_status st=verify_factory(io,workspace,cap,&factory);
 if(st==SU_OK)out->factory_version=factory.version;
 else if(st==SU_IO_ERROR){out->status=SU_IO_ERROR;return;}
 uint32_t active=0;char active_sha[65];
 st=identify_active(io,key,workspace,cap,&active,active_sha);
 if(st==SU_OK)out->active_version=active;
 else if(st==SU_IO_ERROR){out->status=SU_IO_ERROR;return;}
 struct package incoming;
 st=load_manifest(io,UPDATE_INCOMING,key,&incoming);
 if(st==SU_ABSENT){out->status=SU_ABSENT;return;}
 if(st!=SU_OK){out->status=st;return;}
 st=load_payload(io,UPDATE_INCOMING,&incoming,workspace,cap);
 if(st!=SU_OK){out->status=st;return;}
 out->version=incoming.version;
 for(unsigned i=0;i<=64;i++)out->sha[i]=incoming.sha_hex[i];
 out->status=active&&incoming.version<=active?SU_NOT_NEWER:SU_OK;
}

enum signed_update_status signed_update_stage(const struct signed_update_io*io,unsigned char*workspace,size_t cap,struct signed_update_report*out){
 clear_report(out,SU_IO_ERROR);
 if(!io||!io->read_file||!io->write_file||!workspace||cap<SIGNED_UPDATE_WORKSPACE_SIZE)return SU_IO_ERROR;
 unsigned char key[32];
 if(!load_trusted(io,key)){if(out)out->status=SU_BAD_KEY;return SU_BAD_KEY;}
 struct package incoming;
 enum signed_update_status st=load_manifest(io,UPDATE_INCOMING,key,&incoming);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 struct package factory;
 st=verify_factory(io,workspace,cap,&factory);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(out)out->factory_version=factory.version;
 uint32_t active=0;char active_sha[65];
 st=identify_active(io,key,workspace,cap,&active,active_sha);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(out)out->active_version=active;
 if(out){out->version=incoming.version;for(unsigned i=0;i<=64;i++)out->sha[i]=incoming.sha_hex[i];}
 if(incoming.version<=active){if(out)out->status=SU_NOT_NEWER;return SU_NOT_NEWER;}
 st=load_payload(io,UPDATE_INCOMING,&incoming,workspace,cap);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 unsigned evidence=UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY;
 if(update_gate(UPDATE_INSTALL,UPDATE_OWNER_LOCAL,UPDATE_SERVICES,evidence)!=UPDATE_ALLOWED){
  if(out)out->status=SU_DENIED;
  return SU_DENIED;
 }
 char dir[UPDATE_PATH_CAP];
 if(!version_dir(dir,sizeof dir,incoming.sha_hex)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 struct package staged;
 st=verify_bundle(io,dir,key,workspace,cap,&staged);
 if(st==SU_OK&&staged.version==incoming.version&&staged.size==incoming.size&&
    equal(staged.sha,incoming.sha,32)){
  if(out)out->status=SU_STAGED;
  return SU_STAGED;
 }
 st=load_payload(io,UPDATE_INCOMING,&incoming,workspace,cap);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 uint64_t needed=(uint64_t)SIGNED_UPDATE_MANIFEST_SIZE+SIGNED_UPDATE_SIGNATURE_SIZE+incoming.size+UPDATE_HEADROOM;
 if(!enough_space(io,needed,&st)){if(out)out->status=st;return st;}
 if(!write_staged(io,&incoming,workspace)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 st=verify_bundle(io,dir,key,workspace,cap,&staged);
 if(st!=SU_OK||staged.version!=incoming.version||staged.size!=incoming.size||
    !equal(staged.sha,incoming.sha,32)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 if(out)out->status=SU_STAGED;
 return SU_STAGED;
}

enum signed_update_status signed_update_apply(const struct signed_update_io*io,const char sha[65],unsigned char*workspace,size_t cap,struct signed_update_report*out){
 clear_report(out,SU_IO_ERROR);
 if(!io||!io->read_file||!io->replace_file||!workspace||cap<SIGNED_UPDATE_WORKSPACE_SIZE){return SU_IO_ERROR;}
 unsigned char sha_raw[32];
 if(!hex_sha(sha,sha_raw)){if(out)out->status=SU_NOT_STAGED;return SU_NOT_STAGED;}
 char dir[UPDATE_PATH_CAP];
 for(unsigned i=0;i<64;i++)if(sha[i]>='A'&&sha[i]<='F'){if(out)out->status=SU_NOT_STAGED;return SU_NOT_STAGED;}
 if(!version_dir(dir,sizeof dir,sha)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 unsigned char key[32];
 if(!load_trusted(io,key)){if(out)out->status=SU_BAD_KEY;return SU_BAD_KEY;}
 struct package factory;
 enum signed_update_status st=verify_factory(io,workspace,cap,&factory);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(out)out->factory_version=factory.version;
 uint32_t active=0;char active_sha[65];
 st=identify_active(io,key,workspace,cap,&active,active_sha);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(out)out->active_version=active;
 struct package candidate;
 st=verify_bundle(io,dir,key,workspace,cap,&candidate);
 if(st==SU_ABSENT){if(out)out->status=SU_NOT_STAGED;return SU_NOT_STAGED;}
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(!equal(candidate.sha,sha_raw,32)){if(out)out->status=SU_BAD_HASH;return SU_BAD_HASH;}
 if(out){out->version=candidate.version;for(unsigned i=0;i<=64;i++)out->sha[i]=candidate.sha_hex[i];}
 if(candidate.version<=active){if(out)out->status=SU_NOT_NEWER;return SU_NOT_NEWER;}
 unsigned evidence=UPDATE_MANIFEST_VERIFIED|UPDATE_ARTIFACT_VERIFIED|UPDATE_RECOVERY_READY|UPDATE_INSTALL_COMMITTED;
 if(update_gate(UPDATE_ACTIVATE,UPDATE_OWNER_LOCAL,UPDATE_SERVICES,evidence)!=UPDATE_ALLOWED){
  if(out)out->status=SU_DENIED;
  return SU_DENIED;
 }
 if(!enough_space(io,(uint64_t)candidate.size+UPDATE_HEADROOM,&st)){if(out)out->status=st;return st;}
 if(!io->replace_file(io->ctx,UPDATE_ACTIVE,workspace,candidate.size)){
  if(out)out->status=SU_IO_ERROR;
  return SU_IO_ERROR;
 }
 if(!active_matches(io,workspace,cap,candidate.sha)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 if(out)out->status=SU_APPLIED;
 return SU_APPLIED;
}

enum signed_update_status signed_update_rollback(const struct signed_update_io*io,unsigned char*workspace,size_t cap,struct signed_update_report*out){
 clear_report(out,SU_IO_ERROR);
 if(!io||!io->read_file||!io->replace_file||!workspace||cap<SIGNED_UPDATE_WORKSPACE_SIZE)return SU_IO_ERROR;
 struct package factory;
 enum signed_update_status st=verify_factory(io,workspace,cap,&factory);
 if(st!=SU_OK){if(out)out->status=st;return st;}
 if(update_gate(UPDATE_ROLLBACK,UPDATE_OWNER_LOCAL,UPDATE_SERVICES,UPDATE_ROLLBACK_VERIFIED)!=UPDATE_ALLOWED){
  if(out)out->status=SU_DENIED;
  return SU_DENIED;
 }
 if(!enough_space(io,(uint64_t)factory.size+UPDATE_HEADROOM,&st)){if(out)out->status=st;return st;}
 if(!io->replace_file(io->ctx,UPDATE_ACTIVE,workspace,factory.size)){
  if(out)out->status=SU_IO_ERROR;
  return SU_IO_ERROR;
 }
 if(!active_matches(io,workspace,cap,factory.sha)){if(out)out->status=SU_IO_ERROR;return SU_IO_ERROR;}
 if(out){out->version=factory.version;out->factory_version=factory.version;for(unsigned i=0;i<=64;i++)out->sha[i]=factory.sha_hex[i];out->status=SU_ROLLED_BACK;}
 return SU_ROLLED_BACK;
}

const char *signed_update_status_text(enum signed_update_status status){
 switch(status){
 case SU_OK:return "INCOMING PACKAGE VERIFIED - PRESS S TO STAGE";
 case SU_IO_ERROR:return "STORAGE READ OR WRITE FAILED";
 case SU_BAD_KEY:return "TRUSTED SIGNING KEY MISSING OR INVALID";
 case SU_ABSENT:return "NO INCOMING PACKAGE";
 case SU_UNSIGNED:return "UNSIGNED PACKAGE - REFUSED";
 case SU_BAD_SIGNATURE:return "BAD SIGNATURE - REFUSED";
 case SU_INVALID_MANIFEST:return "INVALID PACKAGE MANIFEST - REFUSED";
 case SU_BAD_SIZE:return "WRONG PACKAGE SIZE - REFUSED";
 case SU_BAD_HASH:return "WRONG PACKAGE HASH - REFUSED";
 case SU_NOT_PE:return "NOT AN X64 UEFI APP - REFUSED";
 case SU_NOT_NEWER:return "PACKAGE NOT NEWER THAN ACTIVE BUILD - REFUSED";
 case SU_NO_SPACE:return "NOT ENOUGH FREE SPACE - REFUSED";
 case SU_BAD_RECOVERY:return "FACTORY RECOVERY COPY INVALID - REFUSED";
 case SU_UNKNOWN_ACTIVE:return "ACTIVE BUILD NOT IN VERSIONS - REFUSED";
 case SU_NOT_STAGED:return "NO VERIFIED STAGED PACKAGE - STAGE FIRST";
 case SU_DENIED:return "UPDATE POLICY DENIED";
 case SU_STAGED:return "SIGNED PACKAGE STAGED; ACTIVE AND FACTORY UNCHANGED";
 case SU_APPLIED:return "SIGNED UPDATE APPLIED; POWER OFF TO BOOT IT";
 case SU_ROLLED_BACK:return "FACTORY TRIAL 10 RECOVERY RESTORED";
 case SU_STAGE_SHORT_WRITE:return "STAGING WRITE SHORT - NOT APPLIED";
 case SU_STAGE_READBACK_MISMATCH:return "STAGING READ-BACK MISMATCH - NOT APPLIED";
 case SU_STAGE_BAD_CHECKSUM:return "STAGING CHECKSUM MISMATCH - NOT APPLIED";
 case SU_STAGE_TOO_LARGE:return "UPDATE LENGTH OVER LIMIT - NOT APPLIED";
 case SU_STAGE_TRUNCATED:return "STAGING RECORD TRUNCATED - NOT APPLIED";
 case SU_STAGE_BAD_HEADER:return "STAGING HEADER INVALID - NOT APPLIED";
 default:return "UNKNOWN UPDATE STATUS";
 }
}
