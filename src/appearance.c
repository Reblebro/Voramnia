#include "appearance.h"
const char *const vora_preset_names[VORA_PRESET_COUNT]={"COSMIC","BARE BONES","VOID","AURORA","BLUEPRINT","PORCELAIN","EMBER","MONOLITH"};
const vora_appearance vora_presets[VORA_PRESET_COUNT]={
 {0,0,64,0,1,2},{1,1,32,1,1,1},{2,1,64,1,1,2},{3,3,96,0,1,2},
 {4,2,64,0,1,1},{5,3,48,0,1,2},{6,0,96,0,1,2},{7,1,128,1,0,2}
};
const vora_palette vora_palettes[VORA_PRESET_COUNT]={
 {0x03050c,0x101525,0x151b2e,0x454065,0xe5e8f6,0xa78bfa,0xbfc4d9},
 {0x101010,0x171717,0x222222,0x404040,0xe5e5e5,0x999999,0xb8b8b8},
 {0x030307,0x090912,0x151520,0x303044,0xe9e8f8,0x876ce2,0xb6b4cc},
 {0x082426,0x10383b,0x18474a,0x367b77,0xe2fff7,0x73e6c8,0xb3ded8},
 {0x0b1728,0x14273e,0x1c3853,0x284869,0xdceaff,0x7bade6,0xaecae8},
 {0xe1dcd4,0xf2eee8,0xfaf7f1,0xa39a90,0x211b23,0x694cc0,0x4d4550},
 {0x21100d,0x321a16,0x452720,0x774b37,0xffe9ce,0xffa45b,0xe2b99c},
 {0x121419,0x20232a,0x2b3038,0x404650,0xf4f5f6,0x939ba7,0xc0c3cb}
};
int vora_appearance_valid(vora_appearance a){return a.palette<8&&a.wallpaper<4&&a.icon_size>=32&&a.icon_size<=128&&a.tile<2&&a.labels<2&&(a.text_scale==1||a.text_scale==2);}
int vora_appearance_equal(vora_appearance a,vora_appearance b){return a.palette==b.palette&&a.wallpaper==b.wallpaper&&a.icon_size==b.icon_size&&a.tile==b.tile&&a.labels==b.labels&&a.text_scale==b.text_scale;}
void vora_appearance_chunk(vora_appearance*a,unsigned chunk,vora_appearance b){
 if(!a||!vora_appearance_valid(b))return;
 switch(chunk){case 0:*a=b;break;case 1:a->palette=b.palette;break;case 2:a->wallpaper=b.wallpaper;break;case 3:a->icon_size=b.icon_size;break;case 4:a->tile=b.tile;break;case 5:a->labels=b.labels;break;case 6:a->text_scale=b.text_scale;break;default:break;}
}
unsigned vora_appearance_match(vora_appearance a){for(unsigned i=0;i<8;i++)if(vora_appearance_equal(a,vora_presets[i]))return i;return 8;}
void vora_appearance_cycle(vora_appearance*a,unsigned chunk,int direction){
 if(!a||!vora_appearance_valid(*a))return;
 unsigned forward=direction>0;
 switch(chunk){
 case 0:{unsigned i=vora_appearance_match(*a);*a=vora_presets[(i==8?(forward?0u:7u):(i+(forward?1u:7u))%8u)];break;}
 case 1:a->palette=(a->palette+(forward?1u:7u))%8u;break;
 case 2:a->wallpaper=(a->wallpaper+(forward?1u:3u))%4u;break;
 case 3:a->icon_size=forward?(a->icon_size==128?32:a->icon_size+1):(a->icon_size==32?128:a->icon_size-1);break;
 case 4:a->tile^=1;break;case 5:a->labels^=1;break;case 6:a->text_scale=3-a->text_scale;break;default:break;
 }
}
void vora_appearance_mix(vora_appearance*a,unsigned locks,uint32_t*seed){
 if(!a||!seed||!vora_appearance_valid(*a))return;
 for(unsigned i=1;i<=6;i++)if(!(locks&(1u<<i))){*seed=*seed*1664525u+1013904223u;vora_appearance_chunk(a,i,vora_presets[*seed>>29]);}
}
