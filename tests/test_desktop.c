#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "graphics.h"
static void check_layout(int w,int h){struct desktop d;desktop_init(&d,w,h);for(int i=0;i<ICON_COUNT;i++){assert(d.icons[i].x>=0&&d.icons[i].x+ICON_W<=w);assert(d.icons[i].y>=TOP_H&&d.icons[i].y+ICON_H<=h-BOTTOM_H);for(int j=0;j<i;j++)assert(d.icons[i].x>=d.icons[j].x+ICON_W||d.icons[j].x>=d.icons[i].x+ICON_W||d.icons[i].y>=d.icons[j].y+ICON_H||d.icons[j].y>=d.icons[i].y+ICON_H);}
int x=d.icons[0].x,y=d.icons[0].y;desktop_action(&d,RIGHT);desktop_action(&d,DOWN);assert(d.icons[0].x==x+1&&d.icons[0].y==y+1);desktop_action(&d,STEP);desktop_action(&d,RIGHT);assert(d.icons[0].x==x+17);desktop_action(&d,NEXT);assert(d.selected==1);desktop_action(&d,PREVIOUS);assert(d.selected==0);desktop_place(&d,0,113,179);assert(d.icons[0].x==113&&d.icons[0].y==179);desktop_place(&d,0,-999,-999);assert(d.icons[0].x==0&&d.icons[0].y==TOP_H);desktop_place(&d,0,99999,99999);assert(d.icons[0].x==w-ICON_W&&d.icons[0].y==h-BOTTOM_H-ICON_H);desktop_action(&d,RESET);assert(d.step==1&&d.icons[0].x==x&&d.icons[0].y==y);}
static void render(int w,int h,int format,int save){int stride=w+7;size_t n=(size_t)stride*h;uint32_t*raw=malloc((n+2)*4);assert(raw);for(size_t i=0;i<n+2;i++)raw[i]=0xdeadbeef;struct boot_info b={.framebuffer=(uintptr_t)(raw+1),.framebuffer_size=n*4,.width=w,.height=h,.stride=stride,.format=format,.red=0xf800,.green=0x7e0,.blue=0x1f};struct desktop d;desktop_init(&d,w,h);draw_desktop(&b,&d);assert(raw[0]==0xdeadbeef&&raw[n+1]==0xdeadbeef);for(int y=0;y<h;y++){for(int x=0;x<w;x++)assert(raw[1+(size_t)y*stride+x]!=0xdeadbeef);for(int x=w;x<stride;x++)assert(raw[1+(size_t)y*stride+x]==0xdeadbeef);}assert(raw[1]==(format==0?0x251510:format==1?0x101525:0x10a4));if(save){FILE*f=fopen("build/desktop-preview.ppm","wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",w,h);for(int y=0;y<h;y++)for(int x=0;x<w;x++){uint32_t p=raw[1+(size_t)y*stride+x];unsigned char rgb[3]={p>>16,p>>8,p};fwrite(rgb,1,3,f);}fclose(f);}free(raw);}
static void settings_test(void){
 const int w=640,h=480;size_t bytes=(size_t)w*h*4;
 uint32_t*p=malloc(bytes),*q=malloc(bytes);assert(p&&q);
 struct boot_info b={.framebuffer=(uintptr_t)p,.framebuffer_size=bytes,.width=w,.height=h,.stride=w,.format=1},c=b;c.framebuffer=(uintptr_t)q;
 struct desktop d,o;desktop_init(&d,w,h);draw_desktop(&b,&d);
 int x=d.icons[0].x;assert(!d.settings_open&&d.update_check_result==UPDATE_IDLE);
 o=d;desktop_action(&d,SETTINGS);assert(d.settings_open);redraw_desktop(&b,&o,&d);uint64_t dirty=graphics_writes();draw_desktop(&c,&d);assert(!memcmp(p,q,bytes)&&dirty<graphics_writes());
 desktop_action(&d,RIGHT);assert(d.icons[0].x==x);
 o=d;desktop_action(&d,CHECK_UPDATES);assert(d.update_check_result==UPDATE_UNAVAILABLE);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 o=d;desktop_action(&d,CLOSE_SETTINGS);assert(!d.settings_open&&d.update_check_result==UPDATE_IDLE);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 desktop_action(&d,CHECK_UPDATES);assert(d.update_check_result==UPDATE_IDLE);
 o=d;desktop_mouse(&d,w-20-d.mx,12-d.my,1);assert(d.settings_open);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 desktop_mouse(&d,0,0,0);o=d;desktop_mouse(&d,(w-SETTINGS_W)/2+30-d.mx,(h-SETTINGS_H)/2+SETTINGS_CHECK_Y+8-d.my,1);assert(d.update_check_result==UPDATE_UNAVAILABLE);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 o=d;desktop_action(&d,NEXT);assert(d.settings_page==SETTINGS_DESKTOP);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 o=d;desktop_action(&d,STEP);assert(d.step==16);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 o=d;desktop_action(&d,NEXT);assert(d.settings_page==SETTINGS_APPS);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 desktop_action(&d,STEP);assert(d.step==16);
 d.hardware.valid=1;d.hardware.ram_mib=8192;d.hardware.pci_count=d.hardware.pci_total=12;d.hardware.nvme=1;d.hardware.usb=2;d.hardware.network=1;d.hardware.paging=d.hardware.acpi=1;
 o=d;desktop_action(&d,NEXT);assert(d.settings_page==SETTINGS_HARDWARE);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 desktop_mouse(&d,0,0,0);o=d;desktop_mouse(&d,(w-SETTINGS_W)/2+SETTINGS_TAB_X+8-d.mx,(h-SETTINGS_H)/2+SETTINGS_TAB_Y+8-d.my,1);assert(d.settings_page==SETTINGS_UPDATES);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 o=d;desktop_action(&d,CLOSE_SETTINGS);assert(d.step==16&&!d.settings_open);redraw_desktop(&b,&o,&d);draw_desktop(&c,&d);assert(!memcmp(p,q,bytes));
 free(p);free(q);puts("PASS: integrated settings, manual check unavailable state, modal input and incremental framebuffer equivalence.");
}
int main(void){settings_test();int sizes[][2]={{640,480},{800,600},{1024,768},{1920,1080},{2560,1440}};for(unsigned i=0;i<sizeof sizes/sizeof*sizes;i++)check_layout(sizes[i][0],sizes[i][1]);for(int f=0;f<3;f++)render(640,480,f,0);render(1024,768,1,1);puts("PASS: five resolutions; exact placement, 1/16 pixel steps, selection, reset, clipping; RGB/BGR/masks and padded stride; renderer preview.");}
