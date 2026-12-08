#include "graphics.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum { W=640,H=480,STRIDE=672 };
static uint32_t display[STRIDE*H],expected[STRIDE*H],composite[W*H];
int main(void){
 for(unsigned i=0;i<STRIDE*H;i++)display[i]=expected[i]=0xffeeff00;
 struct boot_info b={.framebuffer=(uintptr_t)display,.framebuffer_size=sizeof display,
                     .width=W,.height=H,.stride=STRIDE,.format=1},r=b;
 r.framebuffer=(uintptr_t)expected;
 struct desktop d,old;
 desktop_init(&d,W,H);
 graphics_firmware_buffer(composite,W);
 draw_firmware_status(&b,&d,FW_DESKTOP);
 draw_desktop(&b,&d);
 old=d;
 desktop_action(&d,NOTES);
 redraw_desktop(&b,&old,&d);
 old=d;
 assert(desktop_note_char(&d,39));
 redraw_desktop(&b,&old,&d);
 const unsigned end=(H-NOTES_H)/2+69;
 const unsigned start=(W-NOTES_W)/2+20;
 assert(display[end*STRIDE+start+4]==0xe5e8f6);
 old=d;
 desktop_mouse(&d,35,-5,0);
 redraw_desktop(&b,&old,&d);
 graphics_firmware_buffer(0,0);
 draw_desktop(&r,&d);
 assert(!memcmp(display,expected,sizeof display));
 for(unsigned row=0;row<H;row++)
  for(unsigned col=W;col<STRIDE;col++)
   assert(display[row*STRIDE+col]==0xffeeff00);
 puts("PASS: composited Notes, apostrophe and cursor agree with full render; framebuffer padding untouched");
}
