#include "desktop.h"
#include "state.h"
#include <assert.h>
#include <string.h>
static unsigned char disk[3][512];
static int rd(void*c,uint64_t s,void*p){(void)c;if(s>2)return 0;memcpy(p,disk[s],512);return 1;}
static int wr(void*c,uint64_t s,const void*p){(void)c;if(s<1||s>2)return 0;memcpy(disk[s],p,512);return 1;}
static int fl(void*c){(void)c;return 1;}
int main(void){
 struct desktop d;desktop_init(&d,2560,1440);assert(d.appearance.icon_size==64);
 assert(desktop_icon_w(&d)==112&&desktop_icon_h(&d)==82);
 desktop_action(&d,SETTINGS);desktop_action(&d,NEXT);desktop_action(&d,DOWN);assert(d.appearance_open);
 desktop_action(&d,RIGHT);assert(d.appearance_draft.palette==1&&d.appearance.palette==0);
 desktop_action(&d,DOWN);desktop_action(&d,STEP);unsigned old=d.appearance_draft.palette;
 desktop_action(&d,MOROS_IMPORT);assert(d.appearance_draft.palette==old);
 desktop_action(&d,CLOSE_SETTINGS);assert(d.appearance_confirm);
 desktop_action(&d,LEFT);assert(!d.appearance_open&&d.appearance.palette==0&&d.appearance.icon_size==64);
 desktop_action(&d,DOWN);desktop_action(&d,RIGHT);desktop_action(&d,APPEARANCE_APPLY);
 assert(!d.appearance_open&&d.appearance.palette==1&&d.appearance.icon_size==32);
 d.appearance.icon_size=97;d.appearance.palette=3;
 struct state_io io={0,rd,wr,fl};struct state_layout l;uint64_t gen;
 state_format_header(disk[0]);assert(state_save(&io,&d,&gen)==1&&state_load(&io,&l)==1);
 assert(vora_appearance_equal(l.appearance,d.appearance));
 struct desktop restored;desktop_init(&restored,3840,2160);state_apply(&restored,&l);
 assert(restored.appearance.icon_size==97&&desktop_icon_h(&restored)==115);
 desktop_action(&restored,MOROS);assert(restored.moros_open);
 for(unsigned i=0;i<8;i++)assert(vora_appearance_valid(vora_presets[i]));
}
