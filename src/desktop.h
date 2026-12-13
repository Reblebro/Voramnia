#ifndef VORAMNIA_DESKTOP_H
#define VORAMNIA_DESKTOP_H
#include <stdint.h>
#include "update_policy.h"
#include "offline_update.h"
 #include "moros_ui.h"
#include "appearance.h"
#include "file_manager.h"
#define NOTE_CAPACITY 240
#define NOTES_W 480
#define NOTES_H 300
#define NOTES_BUTTON_W 92
enum note_status { NOTE_EMPTY, NOTE_SAVED, NOTE_DIRTY, NOTE_SAVE_FAILED, NOTE_VOLATILE };
struct note { unsigned length; char text[NOTE_CAPACITY+1]; };
#define ICON_COUNT 5
#define ICON_W 112
#define ICON_H 82
#define TOP_H 40
#define BOTTOM_H 36
#define SETTINGS_W 480
#define SETTINGS_H 280
#define SETTINGS_TAB_X 12
#define SETTINGS_TAB_Y 36
#define SETTINGS_TAB_W 114
#define SETTINGS_TAB_H 24
#define SETTINGS_STEP_Y 132
#define SETTINGS_STEP_W 240
enum settings_page { SETTINGS_UPDATES, SETTINGS_DESKTOP, SETTINGS_APPS, SETTINGS_HARDWARE, SETTINGS_PAGE_COUNT };
#define SETTINGS_BUTTON_W 136
#define SETTINGS_CHECK_Y 200
#define SETTINGS_CHECK_W 204
#define SETTINGS_CHECK_H 28
struct hardware_report {
 unsigned valid,ram_mib,pci_total,pci_count,nvme,sata,usb,network,display;
 unsigned paging,acpi,ps2_advertised,mouse_ready,layout_storage;
};
struct icon { int x,y; };
struct desktop { file_manager files; vora_appearance appearance,appearance_draft; unsigned appearance_open,appearance_confirm,appearance_row,appearance_locks,appearance_revision; uint32_t appearance_seed; unsigned moros_open; moros_ui moros; int w,h,selected,step; struct icon icons[ICON_COUNT],preferred[ICON_COUNT]; int mx,my,drag,grab_x,grab_y; unsigned buttons,mouse_visible,settings_open,settings_page; enum update_decision update_check_result; unsigned update_check_pending,update_request_pending,update_request_result; struct offline_report offline; unsigned notes_open,notes_storage; enum note_status notes_status; struct note note; struct hardware_report hardware; };
enum action { LEFT, RIGHT, UP, DOWN, NEXT, PREVIOUS, STEP, RESET, SAVE, SETTINGS, CLOSE_SETTINGS, CHECK_UPDATES, NOTES, REQUEST_UPDATE, CANCEL_UPDATE, MOROS, MOROS_FAVORITE, MOROS_IMPORT, MOROS_DETAILS, APPEARANCE_APPLY, FILES, FILE_DELETE };
int desktop_icon_w(const struct desktop*);
int desktop_icon_h(const struct desktop*);
void desktop_appearance_bounds(const struct desktop*,int*,int*,int*,int*);
void desktop_init(struct desktop*,int,int);
void desktop_action(struct desktop*,enum action);
void desktop_place(struct desktop*,int,int,int);
void desktop_resize(struct desktop*,int,int);
int desktop_note_char(struct desktop*,unsigned char);
void desktop_mouse(struct desktop*,int,int,unsigned);
#endif
