#include "io.h"
#include "input.h"
/* Bounded polling; only called when ACPI explicitly advertises an 8042. */
static int ready(void){for(unsigned n=0;n<100000;n++){unsigned s=inb(0x64);if(s==255)return 0;if(!(s&2))return 1;__asm__ volatile("pause");}return 0;}
static int cmd(uint8_t c){if(!ready())return 0;outb(0x64,c);return 1;}
static int data(uint8_t c){if(!ready())return 0;outb(0x60,c);return 1;}
static int reply(int aux){for(unsigned n=0;n<100000;n++){unsigned s=inb(0x64);if(s==255)return -1;if(s&1){unsigned x=inb(0x60);if(!(s&0xc0)&&!!(s&0x20)==aux)return x;}__asm__ volatile("pause");}return -1;}
static int mouse_cmd(uint8_t x){for(int n=0;n<3;n++){if(!cmd(0xd4)||!data(x))return 0;int r=reply(1);if(r==0xfa)return 1;if(r!=0xfe)return 0;}return 0;}
/* Firmware can disable the first port during its handoff. Re-open it and
 * request scanning without changing the controller's translation policy. */
int ps2_keyboard_enable(void){
 if(!cmd(0xae))return 0;
 for(unsigned n=0;n<3;n++){
  if(!data(0xf4))return 0;
  int r=reply(0);
  if(r==0xfa)return 1;
  if(r!=0xfe)return 0;
 }
 return 0;
}
int ps2_mouse_init(void){if(!cmd(0xa8))return 0;if(!mouse_cmd(0xf5)||!mouse_cmd(0xf6)||!mouse_cmd(0xf4)){cmd(0xa7);return 0;}return 1;}
