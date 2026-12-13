#include "moros_prefs.h"
static const unsigned char magic[8]={'M','O','R','O','P','F','0','1'};
static uint64_t get(const unsigned char*p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static void put(unsigned char*p,uint64_t v,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(v>>(8*i));}
static uint32_t crc(const unsigned char*p,unsigned n){
    uint32_t c=~0u;for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return ~c;
}
int moros_controls_valid(uint64_t v){
    return !(v&~MOPT_MASK)&&!(v&(UINT64_C(3)<<30))&&moros_choice(v,MOPT_START_SHIFT,7)<6&&moros_choice(v,MOPT_SOURCE_SHIFT,7)<6&&moros_choice(v,MOPT_ART_SHIFT,3)<3;
}
static int valid(const moros_preferences*p){return p&&p->density<=1&&p->columns<=4&&p->art<=1&&p->expansive<=1&&p->palette<8&&p->finish<=1&&p->type<=1&&moros_controls_valid(p->controls)&&(p->card_width==0||(p->card_width>=144&&p->card_width<=1024))&&(p->art_height==0||(p->art_height>=48&&p->art_height<=1024))&&(p->accent==0||(p->accent>=0x1000000u&&p->accent<=0x1ffffffu));}
static void encode_pref(unsigned char*b,const moros_preferences*p){
    b[0]=(unsigned char)p->density;b[1]=(unsigned char)p->columns;b[2]=(unsigned char)p->art;b[3]=(unsigned char)p->expansive;
    b[4]=(unsigned char)p->palette;b[5]=(unsigned char)p->finish;b[6]=(unsigned char)p->type;
}
static int decode_pref(const unsigned char*b,moros_preferences*p){
    moros_preferences v={b[0],b[1],b[2],b[3],b[4],b[5],b[6],0,0,0,0};
    if(!valid(&v))return 0;
    *p=v;return 1;
}
static void clear_slot(moros_profile*s){
    s->used=0;for(unsigned j=0;j<MOROS_PROFILE_NAME;j++)s->name[j]=0;
    moros_preferences p={0};s->appearance=p;
}
void moros_profiles_init(moros_profiles*p){if(p)for(unsigned i=0;i<MOROS_PROFILE_COUNT;i++)clear_slot(p->slot+i);}
static int name_length(const char*s,unsigned*n){
    if(!s)return 0;
    unsigned visible=0;
    for(unsigned i=0;i<MOROS_PROFILE_NAME;i++){
        unsigned char c=(unsigned char)s[i];
        if(!c){*n=i;return visible!=0;}
        if(c<32||c>126)return 0;
        if(c!=' ')visible=1;
    }
    return 0;
}
int moros_profile_set(moros_profiles*p,unsigned slot,const char*name,const moros_preferences*appearance){
    unsigned n;
    if(!p||slot>=MOROS_PROFILE_COUNT||!valid(appearance)||!name_length(name,&n))return 0;
    /* Copy before modifying to allow name/appearance aliases. */
    char temp[MOROS_PROFILE_NAME];for(unsigned i=0;i<MOROS_PROFILE_NAME;i++)temp[i]=i<n?name[i]:0;
    moros_preferences a=*appearance;a.controls=0;moros_profile*s=p->slot+slot;
    for(unsigned i=0;i<MOROS_PROFILE_NAME;i++)s->name[i]=temp[i];
    s->appearance=a;s->used=1;return 1;
}
int moros_profile_remove(moros_profiles*p,unsigned slot){
    if(!p||slot>=MOROS_PROFILE_COUNT||!p->slot[slot].used)return 0;
    clear_slot(p->slot+slot);return 1;
}
static void copy_profiles(moros_profiles*d,const moros_profiles*s){
    moros_profiles_init(d);
    for(unsigned i=0;i<MOROS_PROFILE_COUNT;i++)if(s->slot[i].used)
        moros_profile_set(d,i,s->slot[i].name,&s->slot[i].appearance);
}
static int decode(const unsigned char*p,moros_preferences*out,moros_profiles*profiles,uint64_t*g){
    unsigned nonzero=0;for(unsigned i=0;i<MOROS_PREF_BLOCK;i++)nonzero|=p[i];if(!nonzero)return 0;
    for(unsigned i=0;i<8;i++)if(p[i]!=magic[i])return -1;
    if(get(p+508,4)!=crc(p,508))return -1;
    uint64_t gen=get(p+8,8);
    if(!gen||!decode_pref(p+16,out)||p[23]>1)return -1;
    enum { COLOR_BASE=24+32*MOROS_PROFILE_COUNT, COLOR_END=COLOR_BASE+4*(MOROS_PROFILE_COUNT+1) };
    out->accent=(uint32_t)get(p+COLOR_BASE,4);if(!valid(out))return -1;
    enum { SIZE_BASE=COLOR_END, SIZE_END=SIZE_BASE+4*(MOROS_PROFILE_COUNT+1) };
    out->card_width=(unsigned)get(p+SIZE_BASE,2);out->art_height=(unsigned)get(p+SIZE_BASE+2,2);if(!valid(out))return -1;
    out->controls=get(p+SIZE_END,8);if(!moros_controls_valid(out->controls))return -1;
    for(unsigned i=SIZE_END+8;i<508;i++)if(p[i])return -1;
    moros_profiles_init(profiles);
    if(!p[23]){
        for(unsigned i=24;i<COLOR_BASE;i++)if(p[i])return -1;
    }else{
        for(unsigned i=0;i<MOROS_PROFILE_COUNT;i++){
            const unsigned char*s=p+24+32*i;
            if(s[0]>1)return -1;
            if(!s[0]){for(unsigned j=1;j<32;j++)if(s[j])return -1;continue;}
            char name[MOROS_PROFILE_NAME];unsigned n;
            for(unsigned j=0;j<MOROS_PROFILE_NAME;j++)name[j]=(char)s[j+1];
            if(!name_length(name,&n))return -1;
            for(unsigned j=n+1;j<MOROS_PROFILE_NAME;j++)if(name[j])return -1;
            moros_preferences a;
            if(!decode_pref(s+25,&a)||!moros_profile_set(profiles,i,name,&a))return -1;
        }
    }
    for(unsigned i=0;i<MOROS_PROFILE_COUNT;i++){
        uint32_t a=(uint32_t)get(p+COLOR_BASE+4*(i+1),4);
        if(!profiles->slot[i].used&&a)return -1;
        profiles->slot[i].appearance.accent=a;
        unsigned width=(unsigned)get(p+SIZE_BASE+4*(i+1),2),height=(unsigned)get(p+SIZE_BASE+4*(i+1)+2,2);
        if(!profiles->slot[i].used&&(width||height))return -1;
        profiles->slot[i].appearance.card_width=width;profiles->slot[i].appearance.art_height=height;
        if(!valid(&profiles->slot[i].appearance))return -1;
    }
    *g=gen;return 1;
}
static int scan(const moros_pref_io*io,moros_preferences*out,moros_profiles*profiles,uint64_t*g,unsigned*slot){
    if(!io||!io->read||!out||!profiles||!g)return -1;
    unsigned char block[MOROS_PREF_BLOCK];moros_preferences a,b;moros_profiles pa,pb;uint64_t ga=0,gb=0;
    if(!io->read(io->ctx,0,block))return -1;
    int va=decode(block,&a,&pa,&ga);
    if(!io->read(io->ctx,1,block))return -1;
    int vb=decode(block,&b,&pb,&gb);
    if(va!=1&&vb!=1){if(va||vb)return -1;*g=0;*slot=1;moros_profiles_init(profiles);return 0;}
    if(va==1&&vb==1&&ga==gb)return -1;
    *slot=va==1&&(vb!=1||ga>gb)?0u:1u;
    *out=*slot?b:a;*g=*slot?gb:ga;copy_profiles(profiles,*slot?&pb:&pa);return 1;
}
int moros_prefs_load_all(const moros_pref_io*io,moros_preferences*out,moros_profiles*profiles,uint64_t*g){
    unsigned slot;return scan(io,out,profiles,g,&slot);
}
int moros_prefs_load(const moros_pref_io*io,moros_preferences*out,uint64_t*g){
    moros_profiles profiles;return moros_prefs_load_all(io,out,&profiles,g);
}
int moros_prefs_save_all(const moros_pref_io*io,const moros_preferences*p,const moros_profiles*profiles,uint64_t*g){
    if(!valid(p)||!io||!io->write||!io->flush)return -1;
    moros_preferences prior;moros_profiles previous;uint64_t gen=0;unsigned slot;
    if(scan(io,&prior,&previous,&gen,&slot)<0||gen==UINT64_MAX)return -1;
    if(!profiles)profiles=&previous;
    unsigned char block[MOROS_PREF_BLOCK],check[MOROS_PREF_BLOCK];
    for(unsigned i=0;i<MOROS_PREF_BLOCK;i++)block[i]=0;
    for(unsigned i=0;i<8;i++)block[i]=magic[i];
    put(block+8,gen+1,8);encode_pref(block+16,p);
    const unsigned color_base=24+32*MOROS_PROFILE_COUNT;put(block+color_base,p->accent,4);
    const unsigned size_base=color_base+4*(MOROS_PROFILE_COUNT+1);put(block+size_base,p->card_width,2);put(block+size_base+2,p->art_height,2);
    put(block+size_base+4*(MOROS_PROFILE_COUNT+1),p->controls,8);
    for(unsigned i=0;i<MOROS_PROFILE_COUNT;i++){
        const moros_profile*s=profiles->slot+i;unsigned n;
        if(s->used>1)return -1;
        if(!s->used)continue;
        if(!valid(&s->appearance)||!name_length(s->name,&n))return -1;
        block[23]=1;unsigned char*b=block+24+32*i;b[0]=1;
        for(unsigned j=0;j<n;j++)b[j+1]=(unsigned char)s->name[j];
        encode_pref(b+25,&s->appearance);put(block+color_base+4*(i+1),s->appearance.accent,4);
        put(block+size_base+4*(i+1),s->appearance.card_width,2);put(block+size_base+4*(i+1)+2,s->appearance.art_height,2);
    }
    put(block+508,crc(block,508),4);
    unsigned target=slot^1u;
    if(!io->write(io->ctx,target,block)||!io->flush(io->ctx)||!io->read(io->ctx,target,check))return -1;
    for(unsigned i=0;i<MOROS_PREF_BLOCK;i++)if(block[i]!=check[i])return -1;
    if(g)*g=gen+1;
    return 1;
}
int moros_prefs_save(const moros_pref_io*io,const moros_preferences*p,uint64_t*g){
    return moros_prefs_save_all(io,p,0,g);
}
