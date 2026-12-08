#ifndef VORAMNIA_GRAPHICS_H
#define VORAMNIA_GRAPHICS_H
#include "uefi.h"
#include "desktop.h"
void draw_desktop(const struct boot_info*,const struct desktop*);
void redraw_desktop(const struct boot_info*,const struct desktop*,const struct desktop*);
uint64_t graphics_writes(void);
#ifdef VORAMNIA_USB_TRIAL
enum { TRIAL_LOOP=1, TRIAL_8042=2, TRIAL_KEY=4, TRIAL_MOUSE=8, TRIAL_PULSE=16 };
void draw_trial_status(const struct boot_info*,const struct desktop*,unsigned);
#endif
#endif
