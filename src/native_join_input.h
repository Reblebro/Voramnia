#ifndef VORAMNIA_NATIVE_JOIN_INPUT_H
#define VORAMNIA_NATIVE_JOIN_INPUT_H
#include "native_init_trial.h"
enum wifi_join_input_result { WIFI_INPUT_READY, WIFI_INPUT_CANCELED, WIFI_INPUT_UNAVAILABLE };
/* Local PS/2 entry only. No credential byte is logged, drawn, or stored. */
enum wifi_join_input_result native_join_capture(const struct boot_info*,
                                                struct wifi_credentials*);
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
/* Explicit local action: F fetches after join, ENTER/ESC joins only. */
int native_update_action_capture(const struct boot_info*,int *fetch);
#endif
#endif
