#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "update_manifest.h"
static unsigned digit(char c){return c<='9'?(unsigned)(c-'0'):(unsigned)(c-'a'+10);}
static void decode(const char*s,unsigned char*out){for(unsigned i=0;i<32;i++)out[i]=(unsigned char)((digit(s[2*i])<<4)|digit(s[2*i+1]));}
static void vector(const char*s,const char*hex){
 unsigned char h[32],expected[32];decode(hex,expected);update_sha256((const unsigned char*)s,strlen(s),h);assert(!memcmp(h,expected,32));
}
int main(void){
 vector("","e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
 vector("abc","ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
 vector("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq","248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
 unsigned char p[65]={0};memcpy(p,"VORAUP01",8);p[8]=1;p[16]=2;p[20]=3;p[24]=3;
 decode("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",p+32);
 struct update_manifest m;
 assert(update_manifest_parse(p,64,&m));
 assert(m.size==3&&m.arch==UPDATE_ARCH_X64&&m.version.minor==2&&m.version.patch==3);
 assert(update_manifest_newer(&m,UPDATE_ARCH_X64,(struct update_version){0,2,2}));
 assert(!update_manifest_newer(&m,UPDATE_ARCH_X64,(struct update_version){0,2,3}));
 assert(!update_manifest_newer(&m,UPDATE_ARCH_X64,(struct update_version){1,0,0}));
 assert(!update_manifest_newer(&m,UPDATE_ARCH_ARM64,(struct update_version){0,0,0}));
 assert(update_artifact_matches(&m,(const unsigned char*)"abc",3));
 assert(!update_artifact_matches(&m,(const unsigned char*)"abd",3));
 assert(!update_artifact_matches(&m,(const unsigned char*)"ab",2));
 assert(!update_artifact_matches(&m,0,3));
 for(size_t n=0;n<64;n++)assert(!update_manifest_parse(p,n,&m));
 assert(!update_manifest_parse(p,65,&m));
 p[8]=3;assert(!update_manifest_parse(p,64,&m));p[8]=2;assert(update_manifest_parse(p,64,&m));
 p[10]=1;assert(!update_manifest_parse(p,64,&m));p[10]=0;
 p[24]=0;assert(!update_manifest_parse(p,64,&m));p[24]=3;
 p[31]=1;assert(!update_manifest_parse(p,64,&m));p[31]=0;
 memset(p+32,0,32);assert(!update_manifest_parse(p,64,&m));
 assert(!update_manifest_parse(0,64,&m)&&!update_manifest_parse(p,64,0));
 puts("PASS: SHA-256 known vectors, manifest bounds, architecture/version selection and artifact integrity.");
}
