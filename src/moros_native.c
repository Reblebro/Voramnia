#include "moros_native.h"
static unsigned char fold(unsigned char c) { return c>='A'&&c<='Z'?(unsigned char)(c+32):c; }
static int contains(const char *s,const char *q) {
    if(!q||!*q)return 1;
    if(!s)return 0;
    for(;*s;s++){
        const char *a=s,*b=q;
        while(*a&&*b&&fold((unsigned char)*a)==fold((unsigned char)*b)){a++;b++;}
        if(!*b)return 1;
    }
    return 0;
}
size_t moros_page(const moros_game *games,size_t count,moros_query q,size_t offset,size_t *indices,size_t capacity,size_t *matched) {
    size_t total=0,written=0;
    if(matched)*matched=0;
    if((count&&!games)||(capacity&&!indices))return 0;
    if(q.filter<MOROS_ALL||q.filter>MOROS_REMOTE||q.source<-1||q.source>MOROS_LOCAL)return 0;
    for(size_t i=0;i<count;i++){
        const moros_game *g=&games[i];
        if(q.source>=0&&(int)g->source!=q.source)continue;
        if(q.filter==MOROS_INSTALLED&&!g->installed)continue;
        if(q.filter==MOROS_REMOTE&&g->installed)continue;
        if(q.filter==MOROS_FAVORITES&&!g->favorite)continue;
        if(!contains(g->title,q.query))continue;
        if(total>=offset&&written<capacity)indices[written++]=i;
        total++;
        if(!matched&&written==capacity)break;
    }
    if(matched)*matched=total;
    return written;
}
static int digits(const char *s) {
    if(!s||!*s)return 0;
    for(;*s;s++)if(*s<'0'||*s>'9')return 0;
    return 1;
}
int moros_plan_launch(const moros_game *g,moros_launch_request *r) {
    if(!r)return 0;
    r->runtime=MOROS_NONE;r->argument=0;
    if(!g)return 0;
    switch(g->runtime){
    case MOROS_STEAM_CLIENT:
        if(g->source!=MOROS_STEAM||!digits(g->external_id))return 0;
        r->argument=g->external_id;break;
    case MOROS_NATIVE_PROCESS:
        if(!g->installed||!g->path||!*g->path)return 0;
        r->argument=g->path;break;
    /* Heroic and emulation need future runtime registration and authorization. */
    default:return 0;
    }
    r->runtime=g->runtime;return 1;
}
