#ifndef VORAMNIA_INPUT_H
#define VORAMNIA_INPUT_H
#include "desktop.h"
struct keyboard {unsigned extended,skip;};
struct mouse {unsigned count;unsigned char packet[3];};
int keyboard_byte(struct keyboard*,unsigned char,enum action*);
int mouse_byte(struct mouse*,unsigned char,int*,int*,unsigned*);
int ps2_mouse_init(void);
#endif
