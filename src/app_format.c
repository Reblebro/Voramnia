#include "app_format.h"
static unsigned u16(const unsigned char*p){return (unsigned)p[0]|(unsigned)p[1]<<8;}
static uint32_t u32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
enum app_format app_identify_header(const unsigned char*p,size_t n){
 if(!p)return APP_UNKNOWN;
 /* ELF64 little-endian, current version, x86-64 executable or shared object. */
 if(n>=64&&p[0]==0x7f&&p[1]=='E'&&p[2]=='L'&&p[3]=='F'&&p[4]==2&&p[5]==1&&p[6]==1&&
    (u16(p+16)==2||u16(p+16)==3)&&u16(p+18)==62&&u32(p+20)==1&&u16(p+52)==64)return APP_ELF64_X86_64_HEADER;
 if(n<64||p[0]!='M'||p[1]!='Z')return APP_UNKNOWN;
 size_t off=u32(p+60);
 if(off<64||off>n||n-off<24)return APP_UNKNOWN;
 const unsigned char*q=p+off;
 if(q[0]!='P'||q[1]!='E'||q[2]||q[3]||u16(q+4)!=0x8664||!(u16(q+22)&2))return APP_UNKNOWN;
 unsigned opt=u16(q+20),sections=u16(q+6);
 if(opt<112||opt>n-off-24||u16(q+24)!=0x20b||!sections||sections>(n-off-24-opt)/40)return APP_UNKNOWN;
 return APP_PE64_X86_64_HEADER;
}

static int equal_bytes(const unsigned char*a,const unsigned char*b,size_t n){
 for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;
 return 1;
}
static int literal(const unsigned char*a,size_t n,const char*b,size_t m){
 return n==m&&equal_bytes(a,(const unsigned char*)b,m);
}
static int ipa_marker(const unsigned char*p,size_t n){
 /* Match only Payload/<nonempty simple name>.app/Info.plist. */
 if(n<8+1+15||!equal_bytes(p,(const unsigned char*)"Payload/",8))return 0;
 size_t i=8;
 while(i<n&&p[i]!='/'){if(p[i]==0||p[i]=='\\')return 0;i++;}
 if(i<=12||!equal_bytes(p+i-4,(const unsigned char*)".app",4))return 0;
 return literal(p+i,n-i,"/Info.plist",11);
}
enum mobile_package app_identify_mobile_package(const unsigned char*p,size_t n){
 /* Bounded classic, single-disk ZIP central-directory inspection.
    No decompression, file extraction, signature verification or execution. */
 if(!p||n<22)return MOBILE_UNKNOWN;
 size_t e=n-22,lo=e>65535?e-65535:0;
 for(;;){
  if(u32(p+e)==0x06054b50u&&u16(p+e+20)==n-e-22)break;
  if(e==lo)return MOBILE_UNKNOWN;
  e--;
 }
 unsigned count=u16(p+e+10);
 if(u16(p+e+4)||u16(p+e+6)||u16(p+e+8)!=count||!count||count>16384)return MOBILE_UNKNOWN;
 size_t off=u32(p+e+16),len=u32(p+e+12);
 if(off>e||len!=e-off)return MOBILE_UNKNOWN;
 size_t cur=off;unsigned apk=0,ipa=0;
 for(unsigned i=0;i<count;i++){
  if(e-cur<46||u32(p+cur)!=0x02014b50u)return MOBILE_UNKNOWN;
  const unsigned char*c=p+cur;
  size_t name=u16(c+28),extra=u16(c+30),comment=u16(c+32);
  if(!name||name+extra+comment>e-cur-46||u16(c+34))return MOBILE_UNKNOWN;
  size_t loc=u32(c+42),compressed=u32(c+20);
  if(loc>off||off-loc<30||u32(p+loc)!=0x04034b50u)return MOBILE_UNKNOWN;
  const unsigned char*l=p+loc;
  size_t ln=u16(l+26),lx=u16(l+28);
  if(ln!=name||ln+lx>off-loc-30||compressed>off-loc-30-ln-lx||
     !equal_bytes(l+30,c+46,name)||u16(l+6)!=u16(c+8)||u16(l+8)!=u16(c+10))return MOBILE_UNKNOWN;
  if(literal(c+46,name,"AndroidManifest.xml",19))apk++;
  if(ipa_marker(c+46,name))ipa++;
  cur+=46+name+extra+comment;
 }
 if(cur!=e)return MOBILE_UNKNOWN;
 if(apk==1&&!ipa)return MOBILE_APK_CANDIDATE;
 if(ipa==1&&!apk)return MOBILE_IPA_CANDIDATE;
 return MOBILE_UNKNOWN;
}
