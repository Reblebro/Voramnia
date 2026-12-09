#ifndef VORAMNIA_NATIVE_WIFI_TIMER_H
#define VORAMNIA_NATIVE_WIFI_TIMER_H
#include "native_wifi_time.h"
struct native_wifi_timer {
 struct wifi_pm pm;
 uint64_t hz,mask;
 enum wifi_time_kind kind;
};
void native_wifi_timer_init(struct native_wifi_timer*,struct wifi_pm);
int native_wifi_delay(struct native_wifi_timer*,unsigned);
int native_wifi_deadline_begin(struct native_wifi_timer*,struct wifi_deadline*,unsigned);
int native_wifi_deadline_poll(struct native_wifi_timer*,struct wifi_deadline*);
#endif
