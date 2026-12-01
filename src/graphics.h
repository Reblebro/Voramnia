#ifndef VORAMNIA_GRAPHICS_H
#define VORAMNIA_GRAPHICS_H
#include "uefi.h"
#include "desktop.h"
void draw_desktop(const struct boot_info*,const struct desktop*);
void redraw_desktop(const struct boot_info*,const struct desktop*,const struct desktop*);
uint64_t graphics_writes(void);
#endif
