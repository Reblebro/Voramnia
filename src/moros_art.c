#include "moros_art.h"
static int valid(const moros_image*i){
    return i&&i->pixels&&i->width&&i->height&&i->width<=4096&&i->height<=4096&&i->stride>=i->width&&i->stride<=8192&&i->count>=(size_t)(i->height-1)*i->stride+i->width;
}
int moros_art_fit(const moros_image*i,int x,int y,int w,int h,int*dx,int*dy,int*dw,int*dh){
    if(!valid(i)||w<1||h<1||w>4096||h>4096||!dx||!dy||!dw||!dh)return 0;
    if((uint64_t)(unsigned)w*i->height<=(uint64_t)(unsigned)h*i->width){
        *dw=w;*dh=(int)((uint64_t)(unsigned)w*i->height/i->width);
    }else{*dh=h;*dw=(int)((uint64_t)(unsigned)h*i->width/i->height);}
    if(*dw<1)*dw=1;
    if(*dh<1)*dh=1;
    *dx=x+(w-*dw)/2;*dy=y+(h-*dh)/2;return 1;
}
typedef struct {unsigned start,end,lo,hi,frac,shrink;} axis;
static axis footprint(unsigned n,unsigned src,unsigned dst){
    axis a={0};
    if(src>dst){
        a.shrink=1;a.lo=(unsigned)((uint64_t)n*src*256u/dst);
        a.hi=(unsigned)((uint64_t)(n+1u)*src*256u/dst);
        a.start=a.lo/256u;a.end=(a.hi-1u)/256u;
    }else{
        /* Center aligned interpolation, clamped at the edge. */
        int64_t q=(int64_t)((uint64_t)(2u*n+1u)*src*128u/dst)-128;
        if(q<0)q=0;
        if(q>(int64_t)(src-1u)*256)q=(int64_t)(src-1u)*256;
        a.start=(unsigned)q/256u;a.end=a.start+(a.start+1u<src);a.frac=(unsigned)q&255u;
        if(!a.frac)a.end=a.start;
    }
    return a;
}
static unsigned weight(axis a,unsigned n){
    if(!a.shrink)return n==a.start?256u-a.frac:a.frac;
    unsigned lo=n*256u,hi=lo+256u;
    if(lo<a.lo)lo=a.lo;
    if(hi>a.hi)hi=a.hi;
    return hi-lo;
}
int moros_art_draw(const moros_image*i,int x,int y,int w,int h,moros_art_row row){
    int dx,dy,dw,dh;if(!row||!moros_art_fit(i,x,y,w,h,&dx,&dy,&dw,&dh))return 0;
    if((unsigned)dw==i->width&&(unsigned)dh==i->height){
        for(int j=0;j<dh;j++)row(dx,dy+j,i->pixels+(size_t)j*i->stride,dw);
        return 1;
    }
    uint32_t scratch[128];
    for(int j=0;j<dh;j++){
        axis ay=footprint((unsigned)j,i->height,(unsigned)dh);
        for(int base=0;base<dw;base+=128){
            int len=dw-base<128?dw-base:128;
            for(int k=0;k<len;k++){
                axis ax=footprint((unsigned)(base+k),i->width,(unsigned)dw);
                uint64_t r=0,g=0,b=0,total=0;
                for(unsigned sy=ay.start;sy<=ay.end;sy++){
                    unsigned wy=weight(ay,sy);const uint32_t*s=i->pixels+(size_t)sy*i->stride;
                    for(unsigned sx=ax.start;sx<=ax.end;sx++){
                        unsigned wt=wy*weight(ax,sx);uint32_t c=s[sx];
                        r+=(uint64_t)((c>>16)&255u)*wt;g+=(uint64_t)((c>>8)&255u)*wt;b+=(uint64_t)(c&255u)*wt;total+=wt;
                    }
                }
                scratch[k]=(uint32_t)(((r+total/2)/total)<<16|((g+total/2)/total)<<8|((b+total/2)/total));
            }
            row(dx+base,dy+j,scratch,len);
        }
    }
    return 1;
}
