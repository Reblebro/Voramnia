#include "app_plan.h"
#include "app_format.h"
#define PAGE 4096ULL
#define USER_MIN 0x10000ULL
#define USER_END 0x0000800000000000ULL
#define IMAGE_LIMIT (256ULL*1024*1024)
static unsigned r16(const unsigned char*p){return (unsigned)p[0]|(unsigned)p[1]<<8;}
static uint32_t r32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t r64(const unsigned char*p){return (uint64_t)r32(p)|((uint64_t)r32(p+4)<<32);}
enum app_destination app_destination_for(const unsigned char*p,size_t n){
 enum app_format f=app_identify_header(p,n);
 enum mobile_package m=app_identify_mobile_package(p,n);
 if(f!=APP_UNKNOWN&&m!=MOBILE_UNKNOWN)return DEST_UNKNOWN;
 if(f==APP_ELF64_X86_64_HEADER)return DEST_LINUX;
 if(f==APP_PE64_X86_64_HEADER)return DEST_WINDOWS;
 if(m==MOBILE_APK_CANDIDATE)return DEST_ANDROID;
 if(m==MOBILE_IPA_CANDIDATE)return DEST_IOS;
 return DEST_UNKNOWN;
}
int app_plan_static_elf(const unsigned char*p,size_t n,struct app_load_plan*out){
 if(!out)return 0;
 out->count=0;out->entry=0;
 if(app_identify_header(p,n)!=APP_ELF64_X86_64_HEADER||r16(p+16)!=2)return 0;
 uint64_t ph=r64(p+32),entry=r64(p+24),total=0;
 unsigned count=r16(p+56),segments=0,entry_ok=0;
 if(r16(p+54)!=56||!count||count>128||ph<64||ph>n||count>(n-ph)/56)return 0;
 for(unsigned i=0;i<count;i++){
  const unsigned char*h=p+(size_t)ph+56*i;
  uint32_t type=r32(h),flags=r32(h+4);
  /* Dynamic linking, interpreter and TLS are outside this initial profile. */
  if(type==2||type==3||type==7)return 0;
  if(type==0x6474e551u&&(flags&1))return 0;
  if(type!=1)continue;
  uint64_t off=r64(h+8),va=r64(h+16),fs=r64(h+32),ms=r64(h+40),align=r64(h+48);
  if(segments==APP_SEGMENT_LIMIT||!ms||fs>ms||off>n||fs>n-off||
     va<USER_MIN||va>=USER_END||ms>USER_END-va||
     (flags&~7u)||!(flags&4)||((flags&3)==3)||
     (off%PAGE)!=(va%PAGE)||
     (align>1&&((align&(align-1))||off%align!=va%align)))return 0;
  uint64_t start=va&~(PAGE-1),end=(va+ms+PAGE-1)&~(PAGE-1);
  if(end-start>IMAGE_LIMIT-total)return 0;
  total+=end-start;
  for(unsigned j=0;j<segments;j++){
   const struct app_segment*s=&out->segments[j];
   uint64_t a=s->address&~(PAGE-1),b=(s->address+s->memory_size+PAGE-1)&~(PAGE-1);
   if(start<b&&a<end)return 0;
  }
  if((flags&1)&&entry>=va&&entry-va<fs)entry_ok=1;
  struct app_segment*s=&out->segments[segments++];
  s->address=va;s->offset=off;s->file_size=fs;s->memory_size=ms;s->flags=flags;
 }
 if(!segments||!entry_ok)return 0;
 out->entry=entry;out->count=segments;
 return 1;
}

/* Initial PE profile: fixed-base x86-64 executable, page-aligned sections,
   no data directories. Produce metadata only; headers are not mapped. */
int app_plan_static_pe(const unsigned char*p,size_t n,struct app_load_plan*out){
 if(!out)return 0;
 out->count=0;out->entry=0;
 if(app_identify_header(p,n)!=APP_PE64_X86_64_HEADER)return 0;
 size_t pe=r32(p+60);
 const unsigned char*c=p+pe;
 unsigned sections=r16(c+6),opt=r16(c+20),characteristics=r16(c+22);
 if(sections>APP_SEGMENT_LIMIT||opt<112||(characteristics&0x2000))return 0;
 const unsigned char*h=c+24;
 uint64_t base=r64(h+24),image=r32(h+56),headers=r32(h+60),ep=r32(h+16);
 uint32_t sa=r32(h+32),fa=r32(h+36),dirs=r32(h+108);
 if(sa!=PAGE||fa<512||fa>PAGE||(fa&(fa-1))||base<USER_MIN||base%65536||
    base>=USER_END||!image||image%PAGE||image>IMAGE_LIMIT||image>USER_END-base||
    !headers||headers>n||headers>image||headers%fa||
    (uint64_t)pe+24+opt+(uint64_t)sections*40>headers||
    ep>=image||dirs>16||dirs>(opt-112u)/8)return 0;
 for(unsigned i=0;i<dirs;i++)if(r32(h+112+i*8)||r32(h+116+i*8))return 0;
 unsigned count=0,entry_ok=0;
 const unsigned char*s=h+opt;
 for(unsigned i=0;i<sections;i++,s+=40){
  uint64_t ms=r32(s+8),rva=r32(s+12),fs=r32(s+16),off=r32(s+20);
  uint32_t ch=r32(s+36);
  unsigned flags;
  /* Normalize PE characteristics into ELF-style R=4 W=2 X=1. */
  flags=(ch&0x20000000u?1u:0u)|(ch&0x80000000u?2u:0u)|(ch&0x40000000u?4u:0u);
  if(!ms||fs>ms||rva%PAGE||rva<((headers+PAGE-1)&~(PAGE-1))||
     rva>=image||ms>image-rva||!(flags&4)||((flags&3)==3))return 0;
  if(fs&&(off<headers||off%fa||fs%fa||off>n||fs>n-off))return 0;
  if(!fs&&off)return 0;
  uint64_t end=(rva+ms+PAGE-1)&~(PAGE-1);
  for(unsigned j=0;j<count;j++){
   const struct app_segment*t=&out->segments[j];
   uint64_t a=t->address-base,b=(a+t->memory_size+PAGE-1)&~(PAGE-1);
   if(rva<b&&a<end)return 0;
   if(fs&&t->file_size&&off<t->offset+t->file_size&&t->offset<off+fs)return 0;
  }
  if((flags&1)&&ep>=rva&&ep-rva<fs)entry_ok=1;
  struct app_segment*t=&out->segments[count++];
  t->address=base+rva;t->offset=off;t->file_size=fs;t->memory_size=ms;t->flags=flags;
 }
 if(!entry_ok)return 0;
 out->entry=base+ep;out->count=count;return 1;
}
