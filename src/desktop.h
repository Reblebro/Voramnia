#ifndef VORAMNIA_DESKTOP_H
#define VORAMNIA_DESKTOP_H
#include <stdint.h>
#define ICON_COUNT 5
#define ICON_W 112
#define ICON_H 82
#define TOP_H 40
#define BOTTOM_H 36
#define SETTINGS_W 480
#define SETTINGS_H 248
#define SETTINGS_BUTTON_W 136
#define SETTINGS_CHECK_Y 174
#define SETTINGS_CHECK_W 204
#define SETTINGS_CHECK_H 28
struct icon { int x,y; };
struct desktop { int w,h,selected,step; struct icon icons[ICON_COUNT],preferred[ICON_COUNT]; int mx,my,drag,grab_x,grab_y; unsigned buttons,mouse_visible,settings_open,update_check_requested; };
enum action { LEFT, RIGHT, UP, DOWN, NEXT, PREVIOUS, STEP, RESET, SAVE, SETTINGS, CLOSE_SETTINGS, CHECK_UPDATES };
void desktop_init(struct desktop*,int,int);
void desktop_action(struct desktop*,enum action);
void desktop_place(struct desktop*,int,int,int);
void desktop_resize(struct desktop*,int,int);
void desktop_mouse(struct desktop*,int,int,unsigned);
#endif
