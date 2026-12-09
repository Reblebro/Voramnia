#ifndef VORAMNIA_NATIVE_WIFI_TIME_H
#define VORAMNIA_NATIVE_WIFI_TIME_H
#include <stddef.h>
#include <stdint.h>
struct wifi_pm {uint16_t port;uint32_t mask;};
enum wifi_time_kind {WIFI_TIME_NONE=0,WIFI_TIME_PM=1,WIFI_TIME_TSC=2};
typedef int (*wifi_time_sample)(void*,uint64_t*);
void wifi_pm_fadt(struct wifi_pm*,const unsigned char*,size_t);
int wifi_wait_ticks(wifi_time_sample,void*,uint64_t,uint64_t,unsigned);
uint64_t wifi_ticks_for_us(uint64_t,unsigned);
/* Long waits accumulate adjacent deltas, including ACPI PM counter
 * wraps. The caller must sample frequently (less than half a wrap)
 * and enforce an external polling limit. */
struct wifi_deadline {
 uint64_t mask,last,remaining;
 unsigned valid;
};
int wifi_deadline_begin(struct wifi_deadline*,wifi_time_sample,void*,uint64_t,uint64_t,unsigned);
/* 1 before deadline; 0 expired; -1 missing/inconsistent timer. */
int wifi_deadline_poll(struct wifi_deadline*,wifi_time_sample,void*);
#endif
