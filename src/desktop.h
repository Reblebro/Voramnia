#ifndef VORAMNIA_DESKTOP_H
#define VORAMNIA_DESKTOP_H
#include <stdint.h>
#include "update_policy.h"
#define ICON_COUNT 5
#define ICON_W 112
#define ICON_H 82
#define TOP_H 40
#define BOTTOM_H 36
#define SETTINGS_W 480
#define SETTINGS_H 280
#define SETTINGS_TAB_X 12
#define SETTINGS_TAB_Y 36
#define SETTINGS_TAB_W 144
#define SETTINGS_TAB_H 24
#define SETTINGS_STEP_Y 132
#define SETTINGS_STEP_W 240
enum settings_page { SETTINGS_UPDATES, SETTINGS_DESKTOP, SETTINGS_APPS, SETTINGS_PAGE_COUNT };
#define SETTINGS_BUTTON_W 136
#define SETTINGS_CHECK_Y 200
#define SETTINGS_CHECK_W 204
#define SETTINGS_CHECK_H 28
struct icon { int x,y; };
struct desktop { int w,h,selected,step; struct icon icons[ICON_COUNT],preferred[ICON_COUNT]; int mx,my,drag,grab_x,grab_y; unsigned buttons,mouse_visible,settings_open,settings_page; enum update_decision update_check_result; };
enum action { LEFT, RIGHT, UP, DOWN, NEXT, PREVIOUS, STEP, RESET, SAVE, SETTINGS, CLOSE_SETTINGS, CHECK_UPDATES };
void desktop_init(struct desktop*,int,int);
void desktop_action(struct desktop*,enum action);
void desktop_place(struct desktop*,int,int,int);
void desktop_resize(struct desktop*,int,int);
void desktop_mouse(struct desktop*,int,int,unsigned);
#endif
