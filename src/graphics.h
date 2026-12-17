#ifndef VORAMNIA_GRAPHICS_H
#define VORAMNIA_GRAPHICS_H
#include "uefi.h"
#include "desktop.h"
#ifdef VORAMNIA_FIRMWARE_DESKTOP
enum { FW_DESKTOP=1, FW_KEY=2, FW_POINTER=4, FW_WLAN=8, FW_8265=16, FW_8265_CSR=32, FW_CLICK=64, FW_NATIVE_PROMPT=128, FW_NET_OPEN=256, FW_NET_REPORT=512, FW_CLOCK_SHIFT=10, FW_CLOCK_MASK=15<<FW_CLOCK_SHIFT, FW_INSPECT_SHIFT=14, FW_INSPECT_MASK=15<<FW_INSPECT_SHIFT };
enum { WIFI_W=500, WIFI_H=264, WIFI_RUN_X=22, WIFI_RUN_Y=180,
       WIFI_RUN_W=222, WIFI_RUN_H=38, WIFI_REPORT_X=258, WIFI_REPORT_W=220, WIFI_CLOSE_W=40, WIFI_TITLE_H=44 };
/* Supply width*height non-display memory, or null to disable. */
void graphics_firmware_buffer(uint32_t*,unsigned);
int graphics_wifi_report(const char*,size_t);
void draw_firmware_status(const struct boot_info*,const struct desktop*,unsigned);
#endif
void draw_desktop(const struct boot_info*,const struct desktop*);
#ifdef VORAMNIA_8265_JOIN_LAB
#include "wifi_credentials.h"
void draw_wifi_credentials_prompt(const struct boot_info*,const struct wifi_credentials*);
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
void draw_update_action_prompt(const struct boot_info*);
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
void draw_persist_update_prompt(const struct boot_info*);
#endif
void redraw_desktop(const struct boot_info*,const struct desktop*,const struct desktop*);
uint64_t graphics_writes(void);
#ifdef VORAMNIA_USB_TRIAL
enum { TRIAL_LOOP=1, TRIAL_8042=2, TRIAL_KEY=4, TRIAL_MOUSE=8, TRIAL_PULSE=16 };
void draw_trial_status(const struct boot_info*,const struct desktop*,unsigned);
#endif
#endif
