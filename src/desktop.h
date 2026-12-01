#ifndef VORAMNIA_DESKTOP_H
#define VORAMNIA_DESKTOP_H
#include <stdint.h>
#define ICON_COUNT 5
#define ICON_W 112
#define ICON_H 82
#define TOP_H 40
#define BOTTOM_H 36
struct icon { int x,y; };
struct desktop { int w,h,selected,step; struct icon icons[ICON_COUNT],preferred[ICON_COUNT]; int mx,my,drag,grab_x,grab_y; unsigned buttons,mouse_visible; };
enum action { LEFT, RIGHT, UP, DOWN, NEXT, PREVIOUS, STEP, RESET, SAVE };
void desktop_init(struct desktop*,int,int);
void desktop_action(struct desktop*,enum action);
void desktop_place(struct desktop*,int,int,int);
void desktop_resize(struct desktop*,int,int);
void desktop_mouse(struct desktop*,int,int,unsigned);
#endif
