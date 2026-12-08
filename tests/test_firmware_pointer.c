/* Exercise the real firmware desktop loop, using fake UEFI console devices. */
#include "uefi_desktop.h"
#include "graphics.h"
#include "uefi_usb_mouse.h"
#include "iwl8265_probe.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned tick, console_reads, last_flags, clock_calls;
static int mx, my, selected_settings, pressed;
static struct handle_tag {int unused;} handles[5];
struct rel_sample {int32_t x,y,z;uint8_t left,right;};
struct rel_mock {void*reset;status (*get)(struct rel_mock*,struct rel_sample*);handle event;const void*mode;};
struct abs_sample {uint64_t x,y,z;uint32_t buttons;};
struct abs_mode {uint64_t minx,miny,minz,maxx,maxy,maxz;uint32_t attrs;};
struct abs_mock {void*reset;status (*get)(struct abs_mock*,struct abs_sample*);handle event;const struct abs_mode*mode;};
struct key {uint16_t scan,unicode;};
struct text_in {void*reset;status (*read)(struct text_in*,struct key*);handle event;};
static int center_x, center_y;
static status read_zero(struct rel_mock*m,struct rel_sample*d){
 (void)m;
 if(tick!=3)return 1; /* A quiet peer must not hide a later input source. */
 *d=(struct rel_sample){0};
 return 0;
}
static status read_motion(struct rel_mock*m,struct rel_sample*d){
 (void)m;
 if(tick==39||tick==40||tick==41||tick==42){
  *d=(struct rel_sample){.x=tick==39?109:tick==41?250:0,
    .y=tick==39?-175:tick==41?110:0,.left=tick==39||tick==41};
  return 0;
 }
 if(tick!=3&&tick!=4&&tick!=5)return 1;
 *d=(struct rel_sample){.x=tick==3?7:0,.y=tick==3?11:0,.left=tick==4};
 return 0;
}
static status read_console(struct rel_mock*m,struct rel_sample*d){
 (void)m;
 if(tick==3){console_reads++;*d=(struct rel_sample){.x=-999999,.y=-999999};return 0;}
 return 1;
}
static struct rel_mock rel[]={{.get=read_console},{.get=read_zero},{.get=read_motion}};
static status read_absolute(struct abs_mock*m,struct abs_sample*d){
 (void)m;
 if(tick<3){*d=(struct abs_sample){.x=1000,.y=0,.buttons=tick<2};return 0;}
 if(tick==31){*d=(struct abs_sample){.x=500,.y=500,.buttons=1};return 0;}
 if(tick==32){*d=(struct abs_sample){.x=300,.y=400,.buttons=1};return 0;}
 if(tick==33){*d=(struct abs_sample){.x=0,.y=0,.buttons=0};return 0;}
 return 1;
}
static const struct abs_mode mode={.maxx=1000,.maxy=1000};
static struct abs_mock abs={.get=read_absolute,.mode=&mode};
static status locate_handles(unsigned t,const struct guid*g,void*k,size_t*n,handle**h){
 (void)t;(void)k;
 static handle relatives[]={handles+0,handles+1,handles+2,handles+3};
 static handle absolutes[]={handles+4};
 if(g->a==0x31878c87){*n=4;*h=relatives;}
 else {*n=1;*h=absolutes;}
 return 0;
}
static status on_handle(handle h,const struct guid*g,void**p){
 (void)g;
 if(h==handles+4)*p=&abs;
 else if(h==handles+3)*p=&rel[2]; /* Duplicate handle must not double movement. */
 else *p=&rel[(struct handle_tag*)h-handles];
 return 0;
}
static status free_fake(void*p){(void)p;return 0;}
static status read_key(struct text_in*m,struct key*k){
 (void)m;
 if(tick==34)*k=(struct key){.scan=14};
 else if(tick==35)*k=(struct key){.unicode='\t'};
 else if(tick==36||tick==37)*k=(struct key){.unicode='w'};
 else if(tick==43||tick==45)*k=(struct key){.scan=18};
 else if(tick==38||tick==44)*k=(struct key){.scan=23};
 else if(tick==46)*k=(struct key){.unicode='n'};
 else return 1;
 return 0;
}
static status delay(size_t n){
 assert(n==5000);
 if(tick<3){
  assert(mx==center_x&&my==center_y&&!selected_settings&&!(last_flags&(FW_POINTER|FW_CLICK)));
 }
 if(tick>=3&&tick<32){
  assert(mx==center_x+7&&my==center_y+11&&!selected_settings&&(last_flags&FW_POINTER));
 }
 if(tick==4)assert(pressed&&(last_flags&FW_CLICK));
 if(tick==5)assert(!pressed);
 if(tick==32||tick==33){
  assert(mx==191&&my==191&&!selected_settings);
  assert(pressed==(tick==32));
 }
 if((tick>=34&&tick<=37)||tick==39||tick==40)assert(last_flags&FW_NET_OPEN);
 if(tick==38||tick==41||tick==42)assert(!(last_flags&FW_NET_OPEN));
 if(tick>=36)assert(clock_calls==1);
 if(tick==43||tick==45)assert(last_flags&FW_NATIVE_PROMPT);
 if(tick==44)assert(!(last_flags&FW_NATIVE_PROMPT));
 tick++;
 assert(tick<=46);
 return 0;
}
void graphics_firmware_buffer(uint32_t*b,unsigned stride){(void)b;(void)stride;}
void draw_firmware_status(const struct boot_info*b,const struct desktop*d,unsigned f){(void)b;(void)d;last_flags=f;}
void draw_desktop(const struct boot_info*b,const struct desktop*d){(void)b;center_x=mx=d->mx;center_y=my=d->my;}
void redraw_desktop(const struct boot_info*b,const struct desktop*old,const struct desktop*d){
 (void)b;(void)old;
 mx=d->mx;my=d->my;selected_settings=d->settings_open;pressed=d->buttons&1;
}
void efi_usb_mouse_open(struct system_table*s,struct efi_usb_mouse*m){(void)s;m->io=0;}
int efi_usb_mouse_poll(struct efi_usb_mouse*m,int*x,int*y,unsigned*b){(void)m;(void)x;(void)y;(void)b;return 0;}
void efi_usb_mouse_close(struct efi_usb_mouse*m){assert(!m->io);}
enum iwl8265_probe_state efi_iwl8265_probe(struct system_table*s){(void)s;return 0;}
enum iwl8265_clock_result efi_iwl8265_clock_test(handle h,struct system_table*s){(void)h;(void)s;clock_calls++;return IWL_CLOCK_NOT_FOUND;}
enum iwl8265_clock_result efi_iwl8265_inspect(struct system_table*s){(void)s;return IWL_CLOCK_NOT_FOUND;}
void efi_iwl8265_report(struct system_table*s,struct iwl8265_report*r){(void)s;(void)r;}
size_t iwl8265_report_text(char*p,size_t n,enum iwl8265_clock_result t,const struct iwl8265_report*r){
 (void)p;(void)n;(void)t;(void)r;return 0;
}
int graphics_wifi_report(const char*p,size_t n){(void)p;(void)n;return 0;}
int main(void){
 struct boot_services bs={0};
 bs.fn[6]=free_fake;bs.fn[16]=on_handle;bs.fn[28]=delay;bs.fn[36]=locate_handles;
 struct text_in in={.read=read_key};
 struct system_table sys={.cin=handles,.conin=&in,.boot=&bs};
 struct boot_info b={.width=640,.height=480};
 efi_input_desktop(handles,&sys,&b);
 assert(tick==46&&console_reads==0&&clock_calls==1);
 puts("PASS: stale absolute corner and duplicate handles, independent relative movement/click, touch release, one-shot Wi-Fi window by keyboard or pointer, and confirmed native handoff");
}
