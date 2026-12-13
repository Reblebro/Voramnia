#include "files.h"
_Static_assert((VF_COUNT*VF_RECORD)%VF_BLOCK==0,"whole blocks");
static void clear(void*p,unsigned n){unsigned char*b=p;for(unsigned i=0;i<n;i++)b[i]=0;}
static void copy(void*d,const void*s,unsigned n){unsigned char*a=d;const unsigned char*b=s;for(unsigned i=0;i<n;i++)a[i]=b[i];}
static int same(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static int name_ok(const char*s){if(!s||!*s||same(s,".")||same(s,".."))return 0;for(unsigned i=0;i<VF_NAME;i++){unsigned char c=(unsigned char)s[i];if(!c)return i>0;if(c<32||c>126||c=='/'||c==92||c==':')return 0;}return 0;}
static int directory(const vf_store*s,unsigned id){return !id||(id<=VF_COUNT&&s->e[id-1].kind==VF_DIRECTORY);}
void vf_init(vf_store*s){clear(s,sizeof *s);}
unsigned vf_find(const vf_store*s,unsigned parent,const char*name){if(!s||!name_ok(name))return 0;for(unsigned i=0;i<VF_COUNT;i++)if(s->e[i].kind&&s->e[i].parent==parent&&same(s->e[i].name,name))return i+1;return 0;}
int vf_valid(const vf_store*s){
 if(!s)return 0;
 for(unsigned i=0;i<VF_COUNT;i++){const vf_entry*e=s->e+i;if(!e->kind)continue;
  if(e->kind>VF_FILE||!directory(s,e->parent)||!name_ok(e->name)||e->length>VF_BYTES||(e->kind==VF_DIRECTORY&&e->length)||vf_find(s,e->parent,e->name)!=i+1)return 0;
  unsigned id=e->parent;for(unsigned n=0;id;n++){if(n>=VF_COUNT||id==i+1||!directory(s,id))return 0;id=s->e[id-1].parent;}
 }
 return 1;
}
static int writable(const vf_store*s){return s&&s->mounted&&!s->error;}
unsigned vf_create(vf_store*s,unsigned parent,const char*name,unsigned kind){
 if(!writable(s)||!directory(s,parent)||!name_ok(name)||vf_find(s,parent,name)||(kind!=VF_FILE&&kind!=VF_DIRECTORY))return 0;
 for(unsigned i=0;i<VF_COUNT;i++){if(!s->e[i].kind){vf_entry*e=s->e+i;clear(e,sizeof *e);e->kind=kind;e->parent=parent;for(unsigned j=0;name[j];j++)e->name[j]=name[j];s->dirty=1;return i+1;}}
 return 0;
}
int vf_write(vf_store*s,unsigned id,const void*data,unsigned n){if(!writable(s)||!id||id>VF_COUNT||s->e[id-1].kind!=VF_FILE||n>VF_BYTES||(n&&!data))return 0;vf_entry*e=s->e+id-1;copy(e->data,data,n);clear(e->data+n,VF_BYTES-n);e->length=n;s->dirty=1;return 1;}
int vf_rename(vf_store*s,unsigned id,const char*name){if(!writable(s)||!id||id>VF_COUNT||!s->e[id-1].kind||!name_ok(name))return 0;vf_entry*e=s->e+id-1;unsigned other=vf_find(s,e->parent,name);if(other&&other!=id)return 0;char tmp[VF_NAME]={0};for(unsigned i=0;name[i];i++)tmp[i]=name[i];copy(e->name,tmp,VF_NAME);s->dirty=1;return 1;}
unsigned vf_children(const vf_store*s,unsigned parent){unsigned n=0;if(s)for(unsigned i=0;i<VF_COUNT;i++)if(s->e[i].kind&&s->e[i].parent==parent)n++;return n;}
unsigned vf_child(const vf_store*s,unsigned parent,unsigned index){if(s)for(unsigned i=0;i<VF_COUNT;i++)if(s->e[i].kind&&s->e[i].parent==parent){if(!index)return i+1;index--;}return 0;}
int vf_remove(vf_store*s,unsigned id){if(!writable(s)||!id||id>VF_COUNT||!s->e[id-1].kind||vf_children(s,id))return 0;clear(&s->e[id-1],sizeof(vf_entry));s->dirty=1;return 1;}
static uint64_t get(const unsigned char*p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static uint32_t crc_more(uint32_t c,const unsigned char*p,unsigned n){for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return c;}
static int magic(const unsigned char*p,const char*s){for(unsigned i=0;i<8;i++)if(p[i]!=(unsigned char)s[i])return 0;return 1;}
static void header(unsigned char*p,const char*s){clear(p,512);copy(p,s,8);}
static void seal(unsigned char*p){put(p+508,~crc_more(~0u,p,508),4);}
static int sealed(const unsigned char*p){return get(p+508,4)==~crc_more(~0u,p,508);}
static int zeros(const unsigned char*p,unsigned n){for(unsigned i=0;i<n;i++)if(p[i])return 0;return 1;}
void vf_format_header(unsigned char p[VF_BLOCK]){header(p,"VORAFS01");put(p+8,VF_VOLUME_BLOCKS,4);put(p+12,VF_COUNT,4);put(p+16,VF_BYTES,4);seal(p);}
static unsigned start(unsigned bank){return 1+bank*VF_BANK_BLOCKS;}
static unsigned char encoded(const vf_store*s,unsigned at){
 const vf_entry*e=&s->e[at/VF_RECORD];unsigned i=at%VF_RECORD;if(!e->kind)return 0;
 if(i==0)return (unsigned char)e->kind;
 if(i==1)return (unsigned char)e->parent;
 if(i>=4&&i<8)return (unsigned char)(e->length>>((i-4)*8));
 if(i>=8&&i<8+VF_NAME)return (unsigned char)e->name[i-8];
 if(i>=64&&i-64<e->length)return e->data[i-64];
 return 0;
}
static int decoded(vf_store*s,unsigned at,unsigned char v){
 vf_entry*e=&s->e[at/VF_RECORD];unsigned i=at%VF_RECORD;
 if(i==0)e->kind=v;
 else if(i==1)e->parent=v;
 else if(i>=4&&i<8)e->length|=(unsigned)v<<((i-4)*8);
 else if(i>=8&&i<8+VF_NAME)e->name[i-8]=(char)v;
 else if(i>=64)e->data[i-64]=v;
 else if(v)return 0;
 return 1;
}
static int canonical(const vf_store*s){
 for(unsigned i=0;i<VF_COUNT;i++){const vf_entry*e=&s->e[i];if(!e->kind){if(e->parent||e->length||!zeros((const unsigned char*)e->name,VF_NAME)||!zeros(e->data,VF_BYTES))return 0;continue;}unsigned n=0;while(n<VF_NAME&&e->name[n])n++;if(n==VF_NAME||!zeros((const unsigned char*)e->name+n,VF_NAME-n)||e->length>VF_BYTES||!zeros(e->data+e->length,VF_BYTES-e->length))return 0;}return vf_valid(s);
}
static int read_bank(vf_store*s,const vf_io*io,unsigned bank,uint64_t*g){
 unsigned char b[512];vf_init(s);
 if(!io->read(io->ctx,start(bank),b))return -1;
 if(zeros(b,512))return 0;
 if(!magic(b,"VORABK01")||!sealed(b)||!get(b+8,8)||get(b+20,4)!=VF_PAYLOAD_BLOCKS||!zeros(b+24,484))return -2;
 uint64_t gen=get(b+8,8);uint32_t want=(uint32_t)get(b+16,4),crc=~0u;
 for(unsigned j=0;j<VF_PAYLOAD_BLOCKS;j++){if(!io->read(io->ctx,start(bank)+1+j,b))return -1;crc=crc_more(crc,b,512);for(unsigned i=0;i<512;i++)if(!decoded(s,j*512+i,b[i]))return -2;}
 if(~crc!=want||!canonical(s))return -2;
 *g=gen;s->generation=gen;s->bank=bank;s->mounted=1;return 1;
}
int vf_mount(vf_store*s,vf_store*scratch,const vf_io*io){
 if(!s||!scratch||s==scratch||!io||!io->read)return -1;
 vf_init(s);unsigned char b[512],expected[512];vf_format_header(expected);
 if(!io->read(io->ctx,0,b))return -1;
 for(unsigned i=0;i<512;i++)if(b[i]!=expected[i])return -1;
 uint64_t ga=0,gb=0;int a=read_bank(s,io,0,&ga),bb=read_bank(scratch,io,1,&gb);
 if(a==-1||bb==-1||(a==1&&bb==1&&ga==gb)||(a!=1&&bb!=1&&(a||bb))){vf_init(s);return -1;}
 if(bb==1&&(a!=1||gb>ga))copy(s,scratch,sizeof *s);
 else if(a!=1){vf_init(s);s->mounted=1;s->bank=1;}
 return 1;
}
int vf_save(vf_store*s,vf_store*scratch,const vf_io*io){
 if(!writable(s)||!scratch||s==scratch||!io||!io->read||!io->write||!io->flush||!canonical(s)||s->generation==UINT64_MAX)return 0;
 if(!s->dirty)return 1;
 unsigned bank=s->bank^1u,at=start(bank);unsigned char b[512],check[512];uint32_t crc=~0u;
 for(unsigned j=0;j<VF_PAYLOAD_BLOCKS;j++){for(unsigned i=0;i<512;i++)b[i]=encoded(s,j*512+i);crc=crc_more(crc,b,512);if(!io->write(io->ctx,at+1+j,b)||!io->read(io->ctx,at+1+j,check))goto fail;for(unsigned i=0;i<512;i++)if(b[i]!=check[i])goto fail;}
 if(!io->flush(io->ctx))goto fail;
 header(b,"VORABK01");put(b+8,s->generation+1,8);put(b+16,~crc,4);put(b+20,VF_PAYLOAD_BLOCKS,4);seal(b);
 if(!io->write(io->ctx,at,b)||!io->flush(io->ctx))goto fail;
 uint64_t gen=0;if(read_bank(scratch,io,bank,&gen)!=1||gen!=s->generation+1)goto fail;
 s->generation=gen;s->bank=bank;s->dirty=0;return 1;
 fail:s->error=1;return 0;
}
