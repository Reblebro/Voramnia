#include "wifi_crypto.h"

static uint32_t rol(uint32_t x,unsigned n){return (x<<n)|(x>>(32-n));}
void wifi_secure_wipe(void*ptr,size_t n){
 if(!ptr)return;
 volatile uint8_t*p=ptr;
 while(n--)*p++=0;
}
static uint32_t load32be(const uint8_t*p){
 return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void store32be(uint8_t*p,uint32_t v){
 p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}
static void sha1_block(struct wifi_sha1*c,const uint8_t*p){
 uint32_t w[80];
 for(unsigned i=0;i<16;i++)w[i]=load32be(p+4*i);
 for(unsigned i=16;i<80;i++)w[i]=rol(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
 uint32_t a=c->h[0],b=c->h[1],d=c->h[2],e=c->h[3],f=c->h[4];
 for(unsigned i=0;i<80;i++){
  uint32_t k,fv;
  if(i<20){fv=(b&d)|((~b)&e);k=0x5a827999u;}
  else if(i<40){fv=b^d^e;k=0x6ed9eba1u;}
  else if(i<60){fv=(b&d)|(b&e)|(d&e);k=0x8f1bbcdcu;}
  else{fv=b^d^e;k=0xca62c1d6u;}
  uint32_t t=rol(a,5)+fv+f+k+w[i];
  f=e;e=d;d=rol(b,30);b=a;a=t;
 }
 c->h[0]+=a;c->h[1]+=b;c->h[2]+=d;c->h[3]+=e;c->h[4]+=f;
}
void wifi_sha1_init(struct wifi_sha1*c){
 c->h[0]=0x67452301u;c->h[1]=0xefcdab89u;c->h[2]=0x98badcfeu;
 c->h[3]=0x10325476u;c->h[4]=0xc3d2e1f0u;c->bytes=0;c->used=0;
}
void wifi_sha1_update(struct wifi_sha1*c,const void*data,size_t n){
 if(!c||(!data&&n))return;
 const uint8_t*p=data;
 c->bytes+=n;
 while(n){
  const size_t take=64-c->used<n?64-c->used:n;
  for(size_t i=0;i<take;i++)c->block[c->used+i]=p[i];
  c->used+=take;p+=take;n-=take;
  if(c->used==64){sha1_block(c,c->block);c->used=0;}
 }
}
void wifi_sha1_final(struct wifi_sha1*c,uint8_t out[20]){
 if(!c||!out)return;
 const uint64_t bits=c->bytes*8;
 c->block[c->used++]=0x80;
 if(c->used>56){
  while(c->used<64)c->block[c->used++]=0;
  sha1_block(c,c->block);c->used=0;
 }
 while(c->used<56)c->block[c->used++]=0;
 for(unsigned i=0;i<8;i++)c->block[56+i]=(uint8_t)(bits>>(56-8*i));
 sha1_block(c,c->block);
 for(unsigned i=0;i<5;i++)store32be(out+4*i,c->h[i]);
 wifi_secure_wipe(c,sizeof *c);
}
void wifi_hmac_sha1(const void*key,size_t key_len,const void*data,size_t data_len,
                    uint8_t out[20]){
 uint8_t k[64],pad[64],inner[20];
 for(unsigned i=0;i<64;i++)k[i]=0;
 if(key&&key_len){
  if(key_len>64){
   struct wifi_sha1 h;wifi_sha1_init(&h);wifi_sha1_update(&h,key,key_len);wifi_sha1_final(&h,k);
  }else{
   const uint8_t*p=key;for(size_t i=0;i<key_len;i++)k[i]=p[i];
  }
 }
 struct wifi_sha1 h;
 for(unsigned i=0;i<64;i++)pad[i]=k[i]^0x36;
 wifi_sha1_init(&h);wifi_sha1_update(&h,pad,64);
 if(data&&data_len)wifi_sha1_update(&h,data,data_len);
 wifi_sha1_final(&h,inner);
 for(unsigned i=0;i<64;i++)pad[i]=k[i]^0x5c;
 wifi_sha1_init(&h);wifi_sha1_update(&h,pad,64);wifi_sha1_update(&h,inner,20);
 wifi_sha1_final(&h,out);
 wifi_secure_wipe(k,sizeof k);wifi_secure_wipe(pad,sizeof pad);wifi_secure_wipe(inner,sizeof inner);
}
int wifi_pbkdf2_sha1(const void*pass,size_t pass_len,const void*salt,size_t salt_len,
                     unsigned iterations,uint8_t*out,size_t out_len){
 if(!out||(!pass&&pass_len)||(!salt&&salt_len)||!iterations||!out_len||iterations>1000000)return 0;
 const uint8_t*p=pass,*s=salt;
 size_t done=0;uint32_t block=1;
 while(done<out_len){
  uint8_t u[20],t[20],sb[64];
  if(salt_len>sizeof sb-4)return 0;
  if(salt_len)for(size_t i=0;i<salt_len;i++)sb[i]=s[i];
  sb[salt_len]=(uint8_t)(block>>24);sb[salt_len+1]=(uint8_t)(block>>16);
  sb[salt_len+2]=(uint8_t)(block>>8);sb[salt_len+3]=(uint8_t)block;
  wifi_hmac_sha1(p,pass_len,sb,salt_len+4,u);
  for(unsigned i=0;i<20;i++)t[i]=u[i];
  for(unsigned i=1;i<iterations;i++){
   wifi_hmac_sha1(p,pass_len,u,20,u);
   for(unsigned j=0;j<20;j++)t[j]^=u[j];
  }
  for(unsigned i=0;i<20&&done<out_len;i++)out[done++]=t[i];
  wifi_secure_wipe(u,sizeof u);wifi_secure_wipe(t,sizeof t);wifi_secure_wipe(sb,sizeof sb);
  block++;
 }
 return 1;
}
void wifi_wpa2_pmk(const void*pass,size_t pass_len,const void*ssid,size_t ssid_len,
                   uint8_t pmk[32]){
 if(pmk&&!wifi_pbkdf2_sha1(pass,pass_len,ssid,ssid_len,4096,pmk,32))wifi_secure_wipe(pmk,32);
}
void wifi_wpa2_prf(const uint8_t pmk[32],const uint8_t*label,size_t label_len,
                   const uint8_t*data,size_t data_len,uint8_t*out,size_t out_len){
 if(!out||!out_len)return;
 const uint8_t zero=0;uint8_t block[20];
 for(size_t pos=0, counter=0;pos<out_len;counter++){
  struct wifi_sha1 inner;
  /* HMAC-SHA1(pmk, label || 0x00 || data || counter) */
  uint8_t k[64],pad[64];
  for(unsigned i=0;i<64;i++)k[i]=0;
  for(unsigned i=0;i<32;i++)k[i]=pmk[i];
  for(unsigned i=0;i<64;i++)pad[i]=k[i]^0x36;
  wifi_sha1_init(&inner);wifi_sha1_update(&inner,pad,64);
  if(label&&label_len)wifi_sha1_update(&inner,label,label_len);
  wifi_sha1_update(&inner,&zero,1);
  if(data&&data_len)wifi_sha1_update(&inner,data,data_len);
  const uint8_t c=(uint8_t)counter;
  wifi_sha1_update(&inner,&c,1);
  uint8_t ih[20];wifi_sha1_final(&inner,ih);
  for(unsigned i=0;i<64;i++)pad[i]=k[i]^0x5c;
  struct wifi_sha1 outer;wifi_sha1_init(&outer);wifi_sha1_update(&outer,pad,64);
  wifi_sha1_update(&outer,ih,20);wifi_sha1_final(&outer,block);
  const size_t take=out_len-pos<20?out_len-pos:20;
  for(size_t i=0;i<take;i++)out[pos+i]=block[i];
  pos+=take;
  wifi_secure_wipe(k,sizeof k);wifi_secure_wipe(pad,sizeof pad);
  wifi_secure_wipe(ih,sizeof ih);wifi_secure_wipe(&inner,sizeof inner);
  wifi_secure_wipe(&outer,sizeof outer);
 }
 wifi_secure_wipe(block,sizeof block);
}
static const uint8_t *min6(const uint8_t*a,const uint8_t*b){
 for(unsigned i=0;i<6;i++)if(a[i]!=b[i])return a[i]<b[i]?a:b;
 return a;
}
void wifi_wpa2_ptk(const uint8_t pmk[32],const uint8_t aa[6],const uint8_t spa[6],
                   const uint8_t anonce[32],const uint8_t snonce[32],uint8_t ptk[48]){
 const uint8_t*a=min6(aa,spa),*b=a==aa?spa:aa;
 const uint8_t*na=min6(anonce,snonce),*nb=na==anonce?snonce:anonce;
 uint8_t data[76];
 for(unsigned i=0;i<6;i++){data[i]=a[i];data[6+i]=b[i];}
 for(unsigned i=0;i<32;i++){data[12+i]=na[i];data[44+i]=nb[i];}
 wifi_wpa2_prf(pmk,(const uint8_t*)"Pairwise key expansion",22,data,sizeof data,ptk,48);
 wifi_secure_wipe(data,sizeof data);
}
int wifi_equal(const void*a,const void*b,size_t n){
 if(!a||!b)return 0;
 const uint8_t*x=a,*y=b;uint8_t d=0;
 for(size_t i=0;i<n;i++)d|=(uint8_t)(x[i]^y[i]);
 return d==0;
}

/* AES-128 inverse cipher, used only for RFC 3394 key unwrap of EAPOL key data. */
static const uint8_t sbox[256]={
0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};
static uint8_t xtime(uint8_t x){return (uint8_t)((x<<1)^((x&0x80)?0x1b:0));}
static uint8_t mul(uint8_t a,uint8_t b){
 uint8_t r=0;
 for(unsigned i=0;i<8;i++){
  if(b&1)r^=a;
  a=xtime(a);b>>=1;
 }
 return r;
}
static void aes_key_expand(const uint8_t key[16],uint8_t rk[176]){
 for(unsigned i=0;i<16;i++)rk[i]=key[i];
 uint8_t rcon=1;
 for(unsigned w=4;w<44;w++){
  uint8_t t[4];
  for(unsigned i=0;i<4;i++)t[i]=rk[(w-1)*4+i];
  if(!(w%4)){
   const uint8_t x=t[0];t[0]=sbox[t[1]]^rcon;t[1]=sbox[t[2]];t[2]=sbox[t[3]];t[3]=sbox[x];
   rcon=xtime(rcon);
  }
  for(unsigned i=0;i<4;i++)rk[w*4+i]=rk[(w-4)*4+i]^t[i];
 }
}
static void aes_decrypt_block(const uint8_t key[16],const uint8_t in[16],uint8_t out[16]){
 uint8_t rk[176],s[16];
 aes_key_expand(key,rk);
 /* Use the standard inverse cipher with a one-time inverse S-box. */
 static uint8_t inv_sbox[256];static unsigned ready=0;
 if(!ready){for(unsigned i=0;i<256;i++)inv_sbox[sbox[i]]=(uint8_t)i;ready=1;}
 for(unsigned i=0;i<16;i++)s[i]=in[i]^rk[160+i];
 for(int round=9;round>=0;round--){
  uint8_t t[16];
  /* InvShiftRows: row r shifts right r bytes (state column-major). */
  for(unsigned col=0;col<4;col++)for(unsigned row=0;row<4;row++)
   t[col*4+row]=s[((col+4-row)&3u)*4+row];
  for(unsigned i=0;i<16;i++)s[i]=inv_sbox[t[i]]^rk[round*16+i];
  if(round==0)break;
  for(unsigned col=0;col<4;col++){
   uint8_t a0=s[col*4],a1=s[col*4+1],a2=s[col*4+2],a3=s[col*4+3];
   s[col*4]=mul(a0,14)^mul(a1,11)^mul(a2,13)^mul(a3,9);
   s[col*4+1]=mul(a0,9)^mul(a1,14)^mul(a2,11)^mul(a3,13);
   s[col*4+2]=mul(a0,13)^mul(a1,9)^mul(a2,14)^mul(a3,11);
   s[col*4+3]=mul(a0,11)^mul(a1,13)^mul(a2,9)^mul(a3,14);
  }
 }
 for(unsigned i=0;i<16;i++)out[i]=s[i];
 wifi_secure_wipe(rk,sizeof rk);wifi_secure_wipe(s,sizeof s);
}
size_t wifi_aes_key_unwrap(const uint8_t kek[16],const void*input,size_t n,void*out,size_t cap){
 if(!kek||!input||!out||n<24||(n&7))return 0;
 const size_t blocks=n/8-1;
 /* WPA2 key-data unwrap is small (one KDE is 24 bytes). Keep the stack
    frame well below the freestanding kernel's guard-page threshold. */
 enum { WIFI_UNWRAP_MAX_BLOCKS=16 };
 if(blocks>WIFI_UNWRAP_MAX_BLOCKS||cap<n-8)return 0;
 const uint8_t*in=input;uint8_t*a=(uint8_t*)out;
 uint8_t A[8],R[WIFI_UNWRAP_MAX_BLOCKS][8];
 if(blocks>sizeof R/sizeof R[0])return 0;
 for(unsigned i=0;i<8;i++)A[i]=in[i];
 for(size_t i=0;i<blocks;i++)for(unsigned j=0;j<8;j++)R[i][j]=in[8+8*i+j];
 for(int j=5;j>=0;j--){
  for(size_t i=blocks;i>0;i--){
   const uint64_t t=(uint64_t)blocks*(uint64_t)j+i;
   uint8_t block[16];
   for(unsigned k=0;k<8;k++)block[k]=A[k]^(uint8_t)(t>>(56-8*k));
   for(unsigned k=0;k<8;k++)block[8+k]=R[i-1][k];
   uint8_t b[16];aes_decrypt_block(kek,block,b);
   for(unsigned k=0;k<8;k++)A[k]=b[k];
   for(unsigned k=0;k<8;k++)R[i-1][k]=b[8+k];
   wifi_secure_wipe(block,sizeof block);wifi_secure_wipe(b,sizeof b);
  }
 }
 static const uint8_t check[8]={0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6};
 if(!wifi_equal(A,check,8)){wifi_secure_wipe(a,cap);wifi_secure_wipe(R,sizeof R);return 0;}
 for(size_t i=0;i<blocks;i++)for(unsigned j=0;j<8;j++)a[8*i+j]=R[i][j];
 wifi_secure_wipe(A,sizeof A);wifi_secure_wipe(R,sizeof R);
 return blocks*8;
}
