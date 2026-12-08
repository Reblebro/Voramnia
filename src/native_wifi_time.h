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
#endif
