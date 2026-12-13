#include "moros_library_store.h"
static const unsigned char magic[8]={'M','O','R','O','L','B','0','1'};
static uint64_t get(const unsigned char*p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static uint32_t crc(const unsigned char*p,size_t n){
    uint32_t v=~0u;for(size_t i=0;i<n;i++){v^=p[i];for(unsigned j=0;j<8;j++)v=(v>>1)^((0u-(v&1u))&0xedb88320u);}return ~v;
}
static void zero(unsigned char*p,size_t n){for(size_t i=0;i<n;i++)p[i]=0;}
static int same(const unsigned char*a,const unsigned char*b,size_t n){for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static int field_size(const char*s,size_t cap,size_t*n){
    if(!s)s="";
    for(size_t i=0;i<cap;i++){unsigned char c=(unsigned char)s[i];if(!c){*n=i;return 1;}if(c<32||c==127)return 0;}
    return 0;
}
static int encode(const moros_catalog*c,unsigned char*b,size_t cap,size_t*length){
    if(!c||c->count>c->capacity||c->count>UINT32_MAX||cap<4)return 0;
    put(b,c->count,4);size_t at=4;
    for(size_t i=0;i<c->count;i++){
        const moros_game*g=c->games+i;const char*s[4]={g->id,g->title,g->path,g->external_id};
        const size_t limits[4]={MOROS_ID_CAP,MOROS_TITLE_CAP,MOROS_PATH_CAP,MOROS_EXTERNAL_CAP};
        size_t n[4];
        if(g->source<MOROS_STEAM||g->source>MOROS_LOCAL||g->runtime<MOROS_NONE||g->runtime>MOROS_EMULATION||
           g->favorite>1||g->installed>1||c->fields[i].platform<MP_OTHER||c->fields[i].platform>MP_RETRO)return 0;
        for(unsigned j=0;j<4;j++)if(!field_size(s[j],limits[j],&n[j]))return 0;
        if(!n[0]||!n[1]||cap-at<12+n[0]+n[1]+n[2]+n[3])return 0;
        b[at++]=(unsigned char)g->source;b[at++]=(unsigned char)g->runtime;
        b[at++]=(unsigned char)c->fields[i].platform;b[at++]=(unsigned char)((g->installed?1:0)|(g->favorite?2:0));
        for(unsigned j=0;j<4;j++){put(b+at,n[j],2);at+=2;}
        for(unsigned j=0;j<4;j++)for(size_t k=0;k<n[j];k++)b[at++]=(unsigned char)s[j][k];
    }
    *length=at;return 1;
}
static int decode(moros_catalog*c,const unsigned char*b,size_t len){
    if(!c||len<4)return 0;
    uint64_t count=get(b,4);if(count>c->capacity)return 0;
    c->count=0;size_t at=4;
    for(size_t i=0;i<(size_t)count;i++){
        if(len-at<12)return 0;
        unsigned source=b[at++],runtime=b[at++],platform=b[at++],flags=b[at++];
        if(flags>3)return 0;
        moros_fields f;
        char*str[4]={f.id,f.title,f.path,f.external_id};
        const size_t limits[4]={sizeof f.id,sizeof f.title,sizeof f.path,sizeof f.external_id};
        size_t n[4];for(unsigned j=0;j<4;j++){n[j]=(size_t)get(b+at,2);at+=2;}
        for(unsigned j=0;j<4;j++){
            if(n[j]>=limits[j]||n[j]>len-at)return 0;
            for(size_t k=0;k<n[j];k++){unsigned char v=b[at++];if(v<32||v==127)return 0;str[j][k]=(char)v;}
            str[j][n[j]]=0;
        }
        /* Cached installed flag is retained as a hint; runtime still must revalidate. */
        moros_game g={f.id,f.title,f.path,f.external_id,(enum moros_source)source,(enum moros_runtime)runtime,(uint8_t)(flags&1u),(uint8_t)(flags>>1)};
        if(moros_catalog_upsert(c,&g,(enum moros_platform)platform)!=MC_ADDED)return 0;
    }
    return at==len;
}
/* 0 empty, -1 invalid contents, -2 transport error, 1 valid. */
static int bank(const moros_library_io*io,unsigned slot,moros_catalog*scratch,unsigned char*b,size_t cap,uint64_t*g){
    unsigned char hdr[MLS_BLOCK],part[MLS_BLOCK];
    unsigned start=slot*MLS_BANK_BLOCKS;
    if(!io->read(io->ctx,start,hdr))return -2;
    unsigned nonzero=0;for(unsigned i=0;i<MLS_BLOCK;i++)nonzero|=hdr[i];if(!nonzero)return 0;
    if(!same(hdr,magic,8)||get(hdr+508,4)!=crc(hdr,508))return -1;
    for(unsigned i=24;i<508;i++)if(hdr[i])return -1;
    uint64_t gen=get(hdr+8,8),length=get(hdr+16,4);
    if(!gen||length<4||length>MLS_PAYLOAD||length>cap)return -1;
    size_t at=0;unsigned block=start+1;
    while(at<length){
        if(!io->read(io->ctx,block++,part))return -2;
        size_t n=(size_t)length-at;if(n>MLS_BLOCK)n=MLS_BLOCK;
        for(size_t i=0;i<n;i++)b[at++]=part[i];
        for(size_t i=n;i<MLS_BLOCK;i++)if(part[i])return -1;
    }
    if(get(hdr+20,4)!=crc(b,(size_t)length)||!decode(scratch,b,(size_t)length))return -1;
    *g=gen;return 1;
}
static int scan(const moros_library_io*io,moros_catalog*scratch,unsigned char*b,size_t cap,uint64_t*g,unsigned*slot){
    if(!io||!io->read||!scratch||!b||cap<MLS_PAYLOAD||!g)return -1;
    uint64_t a=0,z=0;int va=bank(io,0,scratch,b,cap,&a),vb=bank(io,1,scratch,b,cap,&z);
    if(va==-2||vb==-2)return -1;
    if(va!=1&&vb!=1){if(va||vb)return -1;*g=0;*slot=1;return 0;}
    if(va==1&&vb==1&&a==z)return -1;
    *slot=va==1&&(vb!=1||a>z)?0u:1u;*g=*slot?z:a;
    /* Re-read selected bank if the second scan replaced scratch. */
    uint64_t check=0;
    return bank(io,*slot,scratch,b,cap,&check)==1&&check==*g?1:-1;
}
static int disjoint(const moros_catalog*a,const moros_catalog*b){
    return a&&b&&a!=b&&a->games!=b->games&&a->fields!=b->fields&&b->capacity>=a->capacity;
}
int moros_library_load(const moros_library_io*io,moros_catalog*live,moros_catalog*scratch,unsigned char*b,size_t cap,uint64_t*g){
    if(!disjoint(live,scratch)||!g)return -1;
    unsigned slot;uint64_t gen;int r=scan(io,scratch,b,cap,&gen,&slot);
    if(r!=1){if(!r)*g=0;return r;}
    if(scratch->count>live->capacity)return -1;
    /* Full snapshot already validated in scratch. No live mutation on decode failure. */
    live->count=0;
    for(size_t i=0;i<scratch->count;i++)
        if(moros_catalog_upsert(live,scratch->games+i,scratch->fields[i].platform)!=MC_ADDED)return -1;
    live->revision++;*g=gen;return 1;
}
int moros_library_save(const moros_library_io*io,const moros_catalog*live,moros_catalog*scratch,unsigned char*b,size_t cap,uint64_t*g){
    if(!disjoint(live,scratch)||!io||!io->write||!io->flush||!g)return -1;
    unsigned slot;uint64_t gen;int r=scan(io,scratch,b,cap,&gen,&slot);
    if(r<0||gen==UINT64_MAX)return -1;
    size_t len;
    if(!encode(live,b,MLS_PAYLOAD,&len)||!decode(scratch,b,len))return -1;
    unsigned start=(slot^1u)*MLS_BANK_BLOCKS;
    unsigned char part[MLS_BLOCK],check[MLS_BLOCK],hdr[MLS_BLOCK];
    size_t at=0;unsigned block=start+1;
    while(at<len){
        zero(part,sizeof part);
        size_t n=len-at;if(n>MLS_BLOCK)n=MLS_BLOCK;
        for(size_t i=0;i<n;i++)part[i]=b[at+i];
        if(!io->write(io->ctx,block,part)||!io->read(io->ctx,block,check)||!same(part,check,MLS_BLOCK))return -1;
        at+=n;block++;
    }
    if(!io->flush(io->ctx))return -1;
    zero(hdr,sizeof hdr);for(unsigned i=0;i<8;i++)hdr[i]=magic[i];
    put(hdr+8,gen+1,8);put(hdr+16,len,4);put(hdr+20,crc(b,len),4);put(hdr+508,crc(hdr,508),4);
    if(!io->write(io->ctx,start,hdr)||!io->flush(io->ctx)||!io->read(io->ctx,start,check)||!same(hdr,check,MLS_BLOCK))return -1;
    uint64_t verified=0;
    if(bank(io,slot^1u,scratch,b,cap,&verified)!=1||verified!=gen+1)return -1;
    *g=verified;return 1;
}
