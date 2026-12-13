#include "moros_catalog.h"
static int eq(const char*a,const char*b){
    if(!a||!b)return 0;
    while(*a&&*a==*b){a++;b++;}return *a==*b;
}
static unsigned char fold(unsigned char c){return c>='A'&&c<='Z'?(unsigned char)(c+32):c;}
static int ext_eq(const char*a,const char*b){
    if(!a||!b)return 0;
    while(*a&&fold((unsigned char)*a)==fold((unsigned char)*b)){a++;b++;}
    return !*a&&!*b;
}
static int copy_field(char*out,size_t cap,const char*in,int required){
    if(!in)in="";
    if(required&&!*in)return 0;
    for(size_t i=0;i<cap;i++){
        unsigned char c=(unsigned char)in[i];
        if(c&&(c<32||c==127))return 0;
        out[i]=(char)c;if(!c)return 1;
    }
    return 0;
}
static int valid_source(enum moros_source s){return s>=MOROS_STEAM&&s<=MOROS_LOCAL;}
static int valid_runtime(enum moros_runtime r){return r>=MOROS_NONE&&r<=MOROS_EMULATION;}
static void attach(moros_catalog*c,size_t i){
    moros_game*g=c->games+i;moros_fields*f=c->fields+i;
    g->id=f->id;g->title=f->title;g->path=f->path;g->external_id=f->external_id;
}
int moros_catalog_init(moros_catalog*c,moros_game*g,moros_fields*f,size_t cap){
    if(!c||(!g&&cap)||(!f&&cap))return 0;
    c->games=g;c->fields=f;c->count=0;c->capacity=cap;c->revision=1;return 1;
}
int moros_catalog_upsert(moros_catalog*c,const moros_game*g,enum moros_platform platform){
    if(!c||!g||!valid_source(g->source)||!valid_runtime(g->runtime)||platform<MP_OTHER||platform>MP_RETRO||g->installed>1||g->favorite>1)return MC_INVALID;
    /* Validate and copy everything before touching existing rows, including aliased inputs. */
    moros_fields temp;
    if(!copy_field(temp.id,sizeof temp.id,g->id,1)||!copy_field(temp.title,sizeof temp.title,g->title,1)||
       !copy_field(temp.path,sizeof temp.path,g->path,0)||!copy_field(temp.external_id,sizeof temp.external_id,g->external_id,0))return MC_INVALID;
    if(g->runtime==MOROS_STEAM_CLIENT&&g->source!=MOROS_STEAM)return MC_INVALID;
    if(g->runtime==MOROS_HEROIC_CLIENT&&g->source!=MOROS_HEROIC)return MC_INVALID;
    temp.platform=platform;
    size_t i=0;
    for(;i<c->count;i++)if(c->games[i].source==g->source&&eq(c->games[i].id,temp.id))break;
    int existing=i<c->count;
    if(!existing&&i>=c->capacity)return MC_FULL;
    enum moros_source source=g->source;enum moros_runtime runtime=g->runtime;
    uint8_t installed=g->installed,favorite=existing?c->games[i].favorite:g->favorite;
    /* Avoid struct copies requiring a hosted memcpy in the firmware link. */
    unsigned char*dst=(unsigned char*)(c->fields+i);
    const unsigned char*src=(const unsigned char*)&temp;
    /* Copy only initialized string bytes and platform, not stack padding. */
    moros_fields*f=c->fields+i;
    (void)dst;(void)src;
    copy_field(f->id,sizeof f->id,temp.id,1);copy_field(f->title,sizeof f->title,temp.title,1);
    copy_field(f->path,sizeof f->path,temp.path,0);copy_field(f->external_id,sizeof f->external_id,temp.external_id,0);
    f->platform=temp.platform;
    attach(c,i);c->games[i].source=source;c->games[i].runtime=runtime;c->games[i].installed=installed;c->games[i].favorite=favorite;
    if(!existing)c->count++;
    c->revision++;return existing?MC_UPDATED:MC_ADDED;
}
enum moros_platform moros_archive_platform(const char*path){
    if(!path)return MP_OTHER;
    const char*dot=0;
    for(;*path;path++){
        if(*path=='/'||*path=='\\')dot=0;
        else if(*path=='.')dot=path;
    }
    if(!dot)return MP_OTHER;
    if(ext_eq(dot,".wbfs"))return MP_WII;
    if(ext_eq(dot,".rvz")||ext_eq(dot,".gcm"))return MP_GAMECUBE_WII;
    if(ext_eq(dot,".apk")||ext_eq(dot,".xapk"))return MP_ANDROID;
    if(ext_eq(dot,".ipa"))return MP_IOS;
    if(ext_eq(dot,".iso")||ext_eq(dot,".chd")||ext_eq(dot,".cue"))return MP_DISC;
    if(ext_eq(dot,".nes")||ext_eq(dot,".sfc")||ext_eq(dot,".gba")||ext_eq(dot,".n64")||ext_eq(dot,".nds"))return MP_RETRO;
    return MP_OTHER;
}
const char*moros_platform_name(enum moros_platform p){
    switch(p){case MP_PC:return "PC";case MP_WII:return "WII";case MP_GAMECUBE_WII:return "GAMECUBE / WII";
    case MP_ANDROID:return "ANDROID";case MP_IOS:return "IOS";case MP_DISC:return "DISC IMAGE";case MP_RETRO:return "RETRO";
    default:return "OTHER";}
}
int moros_catalog_import_archive(moros_catalog*c,const char*id,const char*title,const char*path){
    /* Host must confirm a regular local file before invoking this import. Extension is a hint only. */
    enum moros_platform platform=moros_archive_platform(path);
    if(platform==MP_OTHER)return MC_INVALID;
    moros_game g={id,title,path,0,MOROS_LOCAL,MOROS_EMULATION,1,0};
    return moros_catalog_upsert(c,&g,platform);
}
int moros_catalog_favorite(moros_catalog*c,size_t i){
    if(!c||i>=c->count)return 0;
    c->games[i].favorite=!c->games[i].favorite;c->revision++;return 1;
}
int moros_catalog_remove(moros_catalog*c,size_t i){
    if(!c||i>=c->count)return 0;
    /* Stable order. No file operation and no hidden allocation. */
    for(size_t j=i;j+1<c->count;j++){
        moros_game*next=c->games+j+1;moros_fields*f=c->fields+j;
        copy_field(f->id,sizeof f->id,next->id,1);copy_field(f->title,sizeof f->title,next->title,1);
        copy_field(f->path,sizeof f->path,next->path,0);copy_field(f->external_id,sizeof f->external_id,next->external_id,0);
        f->platform=c->fields[j+1].platform;attach(c,j);
        c->games[j].source=next->source;c->games[j].runtime=next->runtime;
        c->games[j].installed=next->installed;c->games[j].favorite=next->favorite;
    }
    c->count--;c->revision++;return 1;
}
size_t moros_catalog_source_count(const moros_catalog*c,enum moros_source source){
    size_t n=0;if(!c||!valid_source(source))return 0;
    for(size_t i=0;i<c->count;i++)if(c->games[i].source==source)n++;
    return n;
}
