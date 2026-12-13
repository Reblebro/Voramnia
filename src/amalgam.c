#include "amalgam.h"
_Static_assert(VA_NODES*128u==VA_META_BLOCKS*VA_BLOCK,"metadata format");
/* Freestanding build: never lower buffer initialization to libc memset. */
static void zero(void*p,unsigned n){volatile unsigned char*b=p;for(unsigned i=0;i<n;i++)b[i]=0;}
static void copy(void*p,const void*q,unsigned n){unsigned char*a=p;const unsigned char*b=q;for(unsigned i=0;i<n;i++)a[i]=b[i];}
static int equal(const void*p,const void*q,unsigned n){const unsigned char*a=p,*b=q;for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static int blank(const unsigned char*p,unsigned n){for(unsigned i=0;i<n;i++)if(p[i])return 0;return 1;}
static uint64_t get(const unsigned char*p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static uint32_t crc(uint32_t c,const unsigned char*p,unsigned n){for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return c;}
static void seal(unsigned char*p){put(p+508,~crc(~0u,p,508),4);}
static int sealed(const unsigned char*p){return get(p+508,4)==~crc(~0u,p,508);}
static int same(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static int name_ok(const char*s){if(!s||!*s)return 0;for(unsigned i=0;i<VA_NAME;i++){unsigned char c=(unsigned char)s[i];if(!c)return i&&!same(s,".")&&!same(s,"..");if(c<32||c>126||c=='/'||c==92||c==':')return 0;}return 0;}
static int directory(const va_catalog*c,unsigned p){return !p||(p<=VA_NODES&&c->node[p-1].kind==VA_DIR);}
static unsigned find(const va_catalog*c,unsigned p,const char*n){if(!name_ok(n))return 0;for(unsigned i=0;i<VA_NODES;i++)if(c->node[i].kind&&c->node[i].parent==p&&same(c->node[i].name,n))return i+1;return 0;}
static uint64_t blocks(uint64_t n){return n/VA_BLOCK+(n%VA_BLOCK!=0);}
static int extent_ok(va_extent e,uint64_t n){return e.count&&e.start>=VA_DATA_START&&e.start<n&&e.count<=n-e.start;}
static int overlap(va_extent a,va_extent b){return a.start<b.start+b.count&&b.start<a.start+a.count;}
static int valid(const va_catalog*c,uint64_t n){
 for(unsigned i=0;i<VA_NODES;i++){
  const va_node*a=c->node+i;
  if(!a->kind){if(a->parent||a->used||a->length||a->crc||!blank((const unsigned char*)a->name,VA_NAME))return 0;for(unsigned j=0;j<VA_EXTENTS;j++)if(a->extent[j].start||a->extent[j].count)return 0;continue;}
  if(a->kind>VA_FILE||!directory(c,a->parent)||!name_ok(a->name)||find(c,a->parent,a->name)!=i+1||a->used>VA_EXTENTS)return 0;
  unsigned len=0;while(a->name[len])len++;if(!blank((const unsigned char*)a->name+len,VA_NAME-len))return 0;
  unsigned p=a->parent;for(unsigned j=0;p;j++){if(j>=VA_NODES||p==i+1||!directory(c,p))return 0;p=c->node[p-1].parent;}
  if((a->kind==VA_DIR&&(a->length||a->used||a->crc))||(!a->length&&a->crc))return 0;
  uint64_t total=0;
  for(unsigned j=0;j<VA_EXTENTS;j++){
   va_extent e=a->extent[j];
   if(j>=a->used){if(e.start||e.count)return 0;continue;}
   if(!extent_ok(e,n)||e.count>UINT64_MAX-total)return 0;
   total+=e.count;
   for(unsigned k=0;k<=i;k++){const va_node*b=c->node+k;unsigned lim=k==i?j:b->used;if(lim>VA_EXTENTS)return 0;for(unsigned l=0;l<lim;l++){if(!extent_ok(b->extent[l],n)||overlap(e,b->extent[l]))return 0;}}
  }
  if(total!=blocks(a->length))return 0;
 }
 return 1;
}
void va_header(unsigned char p[VA_BLOCK],uint64_t n){zero(p,VA_BLOCK);copy(p,"VORAAM01",8);put(p+8,n,8);put(p+16,VA_NODES,4);put(p+20,VA_DATA_START,4);put(p+24,VA_GROUP_BLOCKS,4);seal(p);}
static uint64_t bank_start(unsigned bank){return 1u+bank*(1u+VA_META_BLOCKS);}
static void encode(const va_node*a,unsigned char*p){zero(p,128);p[0]=(unsigned char)a->kind;p[1]=(unsigned char)a->used;put(p+4,a->parent,4);put(p+8,a->length,8);put(p+16,a->crc,4);copy(p+24,a->name,VA_NAME);for(unsigned i=0;i<VA_EXTENTS;i++){put(p+64+i*16,a->extent[i].start,8);put(p+72+i*16,a->extent[i].count,8);}}
static int decode(va_node*a,const unsigned char*p){if(!blank(p+2,2)||!blank(p+20,4))return 0;zero(a,sizeof *a);a->kind=p[0];a->used=p[1];a->parent=(unsigned)get(p+4,4);a->length=get(p+8,8);a->crc=(uint32_t)get(p+16,4);copy(a->name,p+24,VA_NAME);for(unsigned i=0;i<VA_EXTENTS;i++){a->extent[i].start=get(p+64+i*16,8);a->extent[i].count=get(p+72+i*16,8);}return 1;}
static int read_bank(const va_io*io,unsigned bank,va_catalog*c,uint64_t*g){
 unsigned char p[VA_BLOCK];zero(c,sizeof *c);
 if(!io->read(io->ctx,bank_start(bank),p))return -1;
 if(blank(p,VA_BLOCK))return 0;
 if(!equal(p,"VORAAMTX",8)||!sealed(p)||!get(p+8,8)||!blank(p+20,488))return -2;
 uint64_t gen=get(p+8,8);uint32_t want=(uint32_t)get(p+16,4),sum=~0u;
 for(unsigned i=0;i<VA_META_BLOCKS;i++){if(!io->read(io->ctx,bank_start(bank)+1+i,p))return -1;sum=crc(sum,p,VA_BLOCK);for(unsigned j=0;j<4;j++)if(!decode(&c->node[i*4+j],p+j*128))return -2;}
 if(~sum!=want||!valid(c,io->blocks))return -2;
 *g=gen;return 1;
}
int va_mount(va_fs*f,const va_io*io){
 if(!f||!io||!io->read||io->blocks<=VA_DATA_START||io->blocks>UINT64_MAX/VA_BLOCK)return 0;
 zero(f,sizeof *f);copy(&f->io,io,sizeof *io);
 unsigned char p[VA_BLOCK],h[VA_BLOCK];va_header(h,io->blocks);
 if(!io->read(io->ctx,0,p)||!equal(p,h,VA_BLOCK))return 0;
 uint64_t a=0,b=0;int ra=read_bank(io,0,&f->live,&a),rb=read_bank(io,1,&f->draft,&b);
 if(ra==-1||rb==-1||(ra==1&&rb==1&&a==b)||(ra!=1&&rb!=1&&(ra||rb)))return 0;
 if(rb==1&&(ra!=1||b>a)){copy(&f->live,&f->draft,sizeof f->live);f->bank=1;f->generation=b;}
 else if(ra==1){f->bank=0;f->generation=a;}else {zero(&f->live,sizeof f->live);f->bank=1;}
 f->mounted=1;return 1;
}
static int tx(const va_fs*f){return f&&f->mounted&&f->transaction&&!f->error;}
int va_begin(va_fs*f){if(!f||!f->mounted||f->transaction||f->error||!f->io.write||!f->io.flush||f->generation==UINT64_MAX)return 0;copy(&f->draft,&f->live,sizeof f->live);f->transaction=1;f->prepared=0;return 1;}
void va_abort(va_fs*f){if(f){f->transaction=0;f->prepared=0;}}
unsigned va_find(const va_fs*f,unsigned p,const char*n){return f&&f->mounted?find(f->transaction?&f->draft:&f->live,p,n):0;}
unsigned va_create(va_fs*f,unsigned p,const char*n,unsigned kind){
 if(!tx(f)||!directory(&f->draft,p)||!name_ok(n)||find(&f->draft,p,n)||(kind!=VA_DIR&&kind!=VA_FILE))return 0;
 for(unsigned i=0;i<VA_NODES;i++){va_node*a=f->draft.node+i;if(!a->kind){zero(a,sizeof *a);a->kind=kind;a->parent=p;for(unsigned j=0;n[j];j++)a->name[j]=n[j];return i+1;}}return 0;
}
int va_move(va_fs*f,unsigned id,unsigned p,const char*n){
 if(!tx(f)||!id||id>VA_NODES||!f->draft.node[id-1].kind||!directory(&f->draft,p)||!name_ok(n))return 0;
 unsigned other=find(&f->draft,p,n);if(other&&other!=id)return 0;
 for(unsigned a=p;a;a=f->draft.node[a-1].parent)if(a==id)return 0;
 char name[VA_NAME]={0};for(unsigned i=0;n[i];i++)name[i]=n[i];va_node*a=f->draft.node+id-1;a->parent=p;copy(a->name,name,VA_NAME);return 1;
}
int va_remove(va_fs*f,unsigned id){if(!tx(f)||!id||id>VA_NODES||!f->draft.node[id-1].kind)return 0;for(unsigned i=0;i<VA_NODES;i++)if(f->draft.node[i].kind&&f->draft.node[i].parent==id)return 0;zero(&f->draft.node[id-1],sizeof(va_node));return 1;}
static int fail(va_fs*f){f->error=1;f->transaction=0;return 0;}
static int prepare(va_fs*f){
 if(f->prepared)return 1;
 unsigned char p[VA_BLOCK];zero(p,VA_BLOCK);
 /* Retire the inactive metadata header before reusing its former data.
    The active generation and every extent it references remain untouched. */
 if(!f->io.write(f->io.ctx,bank_start(f->bank^1u),p)||!f->io.flush(f->io.ctx))return fail(f);
 f->prepared=1;return 1;
}
/* Gap search is proportional to metadata extents, not disk capacity.
   Includes committed and draft allocations, so neither may be overwritten. */
static void scan(const va_catalog*c,uint64_t at,uint64_t*end,uint64_t*next){
 for(unsigned i=0;i<VA_NODES;i++)for(unsigned j=0;j<c->node[i].used;j++){
  va_extent e=c->node[i].extent[j];if(e.start<=at&&e.start+e.count>*end)*end=e.start+e.count;
  if(e.start>at&&e.start<*next)*next=e.start;
 }
}
static va_extent gap(va_fs*f,uint64_t begin,uint64_t limit,uint64_t want){
 va_extent best={0,0};uint64_t at=begin;
 while(at<limit){uint64_t end=at,next=limit;scan(&f->live,at,&end,&next);scan(&f->draft,at,&end,&next);if(end>at){at=end;continue;}uint64_t n=next-at;if(n>=want)return (va_extent){at,want};if(n>best.count)best=(va_extent){at,n};at=next;}
 return best;
}
int va_replace(va_fs*f,unsigned id,uint64_t length,va_source source,void*ctx){
 if(!tx(f)||!id||id>VA_NODES||f->draft.node[id-1].kind!=VA_FILE||(length&&!source))return 0;
 va_node*a=f->draft.node+id-1,previous;copy(&previous,a,sizeof previous);
 a->length=length;a->used=0;a->crc=0;zero(a->extent,sizeof a->extent);
 uint64_t remaining=blocks(length);
 /* Locality hint distributes independent files across allocation groups. */
 uint64_t groups=(f->io.blocks-VA_DATA_START)/VA_GROUP_BLOCKS;
 uint64_t start=VA_DATA_START+(groups?(id-1)%groups*VA_GROUP_BLOCKS:0);
 uint64_t end=f->io.blocks-start>VA_GROUP_BLOCKS?start+VA_GROUP_BLOCKS:f->io.blocks;
 while(remaining&&a->used<VA_EXTENTS){
  va_extent e=gap(f,start,end,remaining);
  if(e.count<remaining)e=gap(f,VA_DATA_START,f->io.blocks,remaining);
  if(!e.count)break;
  a->extent[a->used++]=e;remaining-=e.count;
 }
 if(remaining){copy(a,&previous,sizeof previous);return 0;}
 if(!length)return 1;
 if(!prepare(f))return 0;
 unsigned char p[VA_BLOCK],check[VA_BLOCK];uint64_t offset=0;uint32_t sum=~0u;
 for(unsigned i=0;i<a->used;i++)for(uint64_t j=0;j<a->extent[i].count;j++){
  unsigned n=length-offset>VA_BLOCK?VA_BLOCK:(unsigned)(length-offset);zero(p,VA_BLOCK);
  if(!source(ctx,offset,p,n)){return fail(f);}
  sum=crc(sum,p,n);uint64_t lba=a->extent[i].start+j;
  if(!f->io.write(f->io.ctx,lba,p)||!f->io.read(f->io.ctx,lba,check)||!equal(p,check,VA_BLOCK))return fail(f);
  offset+=n;
 }
 a->crc=~sum;return 1;
}
struct clone_source {va_fs*f;unsigned id;};
static int clone_read(void*c,uint64_t offset,void*p,unsigned n){struct clone_source*s=c;return va_read(s->f,s->id,offset,p,n);}
unsigned va_clone(va_fs*f,unsigned id,unsigned parent,const char*name){
 if(!tx(f)||!id||id>VA_NODES||f->live.node[id-1].kind!=VA_FILE||!directory(&f->draft,parent)||!name_ok(name)||find(&f->draft,parent,name))return 0;
 if(!va_verify(f,id))return 0;
 const va_node*src=f->live.node+id-1;unsigned dest=va_create(f,parent,name,VA_FILE);if(!dest)return 0;
 struct clone_source c={f,id};
 if(!va_replace(f,dest,src->length,clone_read,&c)){if(tx(f))va_remove(f,dest);return 0;}
 if(f->draft.node[dest-1].crc!=src->crc){fail(f);return 0;}
 return dest;
}
int va_commit(va_fs*f){
 if(!tx(f)||!valid(&f->draft,f->io.blocks)||!prepare(f))return 0;
 unsigned bank=f->bank^1u;uint64_t at=bank_start(bank);unsigned char p[VA_BLOCK],check[VA_BLOCK];uint32_t sum=~0u;
 for(unsigned i=0;i<VA_META_BLOCKS;i++){
  for(unsigned j=0;j<4;j++)encode(f->draft.node+i*4+j,p+j*128);
  sum=crc(sum,p,VA_BLOCK);
  if(!f->io.write(f->io.ctx,at+1+i,p)||!f->io.read(f->io.ctx,at+1+i,check)||!equal(p,check,VA_BLOCK))return fail(f);
 }
 if(!f->io.flush(f->io.ctx))return fail(f);
 zero(p,VA_BLOCK);copy(p,"VORAAMTX",8);put(p+8,f->generation+1,8);put(p+16,~sum,4);seal(p);
 if(!f->io.write(f->io.ctx,at,p)||!f->io.flush(f->io.ctx)||!f->io.read(f->io.ctx,at,check)||!equal(p,check,VA_BLOCK))return fail(f);
 copy(&f->live,&f->draft,sizeof f->live);f->bank=bank;f->generation++;f->transaction=f->prepared=0;
 for(unsigned i=0;i<VA_CACHE_SLOTS;i++)f->cache[i].valid=0;
 return 1;
}
static const unsigned char* cached(va_fs*f,uint64_t lba){
 for(unsigned i=0;i<VA_CACHE_SLOTS;i++)if(f->cache[i].valid&&f->cache[i].lba==lba)return f->cache[i].bytes;
 va_cache*c=f->cache+f->next_cache;f->next_cache=(f->next_cache+1)%VA_CACHE_SLOTS;c->valid=0;
 if(!f->io.read(f->io.ctx,lba,c->bytes))return 0;
 c->lba=lba;c->valid=1;return c->bytes;
}
int va_read(va_fs*f,unsigned id,uint64_t offset,void*out,unsigned n){
 if(!f||!f->mounted||!id||id>VA_NODES||(!out&&n))return 0;
 const va_node*a=f->live.node+id-1;if(a->kind!=VA_FILE||offset>a->length||n>a->length-offset)return 0;
 unsigned char*p=out;
 while(n){uint64_t logical=offset/VA_BLOCK,lba=0;for(unsigned i=0;i<a->used;i++){if(logical<a->extent[i].count){lba=a->extent[i].start+logical;break;}logical-=a->extent[i].count;}if(!lba)return 0;
  const unsigned char*s=cached(f,lba);if(!s)return 0;unsigned off=(unsigned)(offset%VA_BLOCK),take=VA_BLOCK-off;if(take>n)take=n;copy(p,s+off,take);p+=take;offset+=take;n-=take;
 }return 1;
}
int va_verify(va_fs*f,unsigned id){
 if(!f||!f->mounted||!id||id>VA_NODES||f->live.node[id-1].kind!=VA_FILE)return 0;
 unsigned char p[VA_BLOCK];uint64_t len=f->live.node[id-1].length;uint32_t sum=~0u;
 /* Force media reads for explicit verification. */
 for(unsigned i=0;i<VA_CACHE_SLOTS;i++)f->cache[i].valid=0;
 for(uint64_t at=0;at<len;){unsigned n=len-at>VA_BLOCK?VA_BLOCK:(unsigned)(len-at);if(!va_read(f,id,at,p,n))return 0;sum=crc(sum,p,n);at+=n;}
 return ~sum==f->live.node[id-1].crc;
}
