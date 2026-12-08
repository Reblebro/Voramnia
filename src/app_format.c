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
