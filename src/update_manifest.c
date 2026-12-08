#include "update_manifest.h"
static const uint32_t k[64]={
 0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
 0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
 0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
 0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
 0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
 0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
 0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
 0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u};
static uint32_t rot(uint32_t v,unsigned n){return (v>>n)|(v<<(32-n));}
static void compress(uint32_t s[8],const unsigned char*p){
 uint32_t w[64];for(unsigned i=0;i<16;i++)w[i]=(uint32_t)p[4*i]<<24|(uint32_t)p[4*i+1]<<16|(uint32_t)p[4*i+2]<<8|p[4*i+3];
 for(unsigned i=16;i<64;i++){uint32_t x=w[i-15],y=w[i-2];w[i]=(rot(y,17)^rot(y,19)^(y>>10))+w[i-7]+(rot(x,7)^rot(x,18)^(x>>3))+w[i-16];}
 uint32_t a=s[0],b=s[1],c=s[2],d=s[3],e=s[4],f=s[5],g=s[6],h=s[7];
 for(unsigned i=0;i<64;i++){
  uint32_t t=h+(rot(e,6)^rot(e,11)^rot(e,25))+((e&f)^(~e&g))+k[i]+w[i];
  uint32_t u=(rot(a,2)^rot(a,13)^rot(a,22))+((a&b)^(a&c)^(b&c));
  h=g;g=f;f=e;e=d+t;d=c;c=b;b=a;a=t+u;
 }
 s[0]+=a;s[1]+=b;s[2]+=c;s[3]+=d;s[4]+=e;s[5]+=f;s[6]+=g;s[7]+=h;
}
void update_hash_init(struct update_hash*h){
 static const uint32_t initial[8]={0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
 for(unsigned i=0;i<8;i++)h->state[i]=initial[i];
 h->bytes=0;h->used=0;
}
void update_hash_feed(struct update_hash*h,const unsigned char*p,size_t n){
 h->bytes+=(uint64_t)n;
 while(n){
  if(!h->used&&n>=64){compress(h->state,p);p+=64;n-=64;continue;}
  unsigned room=64-h->used;size_t take=n<room?n:room;
  for(size_t i=0;i<take;i++)h->tail[h->used+i]=p[i];
  h->used+=(unsigned)take;p+=take;n-=take;
  if(h->used==64){compress(h->state,h->tail);h->used=0;}
 }
}
void update_hash_finish(struct update_hash*h,unsigned char out[32]){
 uint64_t bits=h->bytes*8;unsigned n=h->used;
 h->tail[n++]=0x80;
 if(n>56){while(n<64)h->tail[n++]=0;compress(h->state,h->tail);n=0;}
 while(n<56)h->tail[n++]=0;
 for(unsigned i=0;i<8;i++)h->tail[63-i]=(unsigned char)(bits>>(8*i));
 compress(h->state,h->tail);
 for(unsigned i=0;i<32;i++)out[i]=(unsigned char)(h->state[i/4]>>(24-8*(i%4)));
}
void update_sha256(const unsigned char*p,size_t n,unsigned char out[32]){
 struct update_hash h;update_hash_init(&h);update_hash_feed(&h,p,n);update_hash_finish(&h,out);
}
static uint32_t le32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int update_manifest_parse(const unsigned char*p,size_t n,struct update_manifest*out){
 static const unsigned char magic[8]={'V','O','R','A','U','P','0','1'};
 if(!p||!out||n!=UPDATE_MANIFEST_SIZE)return 0;
 for(unsigned i=0;i<8;i++)if(p[i]!=magic[i])return 0;
 unsigned arch=p[8]|(unsigned)p[9]<<8;
 if((arch!=UPDATE_ARCH_X64&&arch!=UPDATE_ARCH_ARM64)||p[10]||p[11])return 0;
 uint64_t size=(uint64_t)le32(p+24)|((uint64_t)le32(p+28)<<32);
 if(!size||size>UPDATE_ARTIFACT_LIMIT)return 0;
 unsigned nonzero=0;for(unsigned i=0;i<32;i++)nonzero|=p[32+i];if(!nonzero)return 0;
 out->version.major=le32(p+12);out->version.minor=le32(p+16);out->version.patch=le32(p+20);
 out->arch=(enum update_arch)arch;out->size=size;
 for(unsigned i=0;i<32;i++)out->sha256[i]=p[32+i];
 return 1;
}
int update_version_compare(struct update_version a,struct update_version b){
 if(a.major!=b.major)return a.major>b.major?1:-1;
 if(a.minor!=b.minor)return a.minor>b.minor?1:-1;
 return a.patch==b.patch?0:a.patch>b.patch?1:-1;
}
int update_manifest_newer(const struct update_manifest*m,enum update_arch arch,struct update_version current){
 return m&&(arch==UPDATE_ARCH_X64||arch==UPDATE_ARCH_ARM64)&&m->arch==arch&&update_version_compare(m->version,current)>0;
}
int update_artifact_matches(const struct update_manifest*m,const unsigned char*p,size_t n){
 if(!m||!p||!n||n>UPDATE_ARTIFACT_LIMIT||m->size!=n)return 0;
 unsigned char hash[32];update_sha256(p,n,hash);
 unsigned difference=0;for(unsigned i=0;i<32;i++)difference|=hash[i]^m->sha256[i];
 return difference==0;
}
