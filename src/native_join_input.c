#include "native_join_input.h"
#include "graphics.h"
#include "input.h"
#include "io.h"

/* Wait for one keyboard byte. Mouse bytes and 8042 error flags are dropped.
 * The caller controls the prompt; this loop never echoes or logs the key. */
static int next_scan(unsigned char*out){
 for(;;){
  const unsigned char st=inb(0x64);
  if(st==0xff)return 0;
  if(!(st&1))continue;
  const unsigned char data=inb(0x60);
  if(st&0xc0)continue;
  if(st&0x20)continue;
  *out=data;
  return 1;
 }
}
enum wifi_join_input_result native_join_capture(const struct boot_info*b,
                                                struct wifi_credentials*c){
 if(!b||!c)return WIFI_INPUT_UNAVAILABLE;
 wifi_credentials_init(c);
 draw_wifi_credentials_prompt(b,c);
 if(!b->acpi.has_8042)return WIFI_INPUT_UNAVAILABLE;
 if(!ps2_keyboard_enable())return WIFI_INPUT_UNAVAILABLE;
 for(;;){
  unsigned char code=0;
  if(!next_scan(&code))return WIFI_INPUT_UNAVAILABLE;
  const enum wifi_cred_result r=wifi_credentials_scan(c,code);
  draw_wifi_credentials_prompt(b,c);
  if(r==WIFI_CRED_ACCEPT&&c->field==WIFI_CRED_FIELD_READY)return WIFI_INPUT_READY;
  if(r==WIFI_CRED_CANCEL){
   wifi_credentials_destroy(c);
   return WIFI_INPUT_CANCELED;
  }
 }
}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
int native_update_action_capture(const struct boot_info*b,int *fetch){
 if(!b||!fetch)return 0;
 *fetch=0;
 draw_update_action_prompt(b);
 if(!b->acpi.has_8042)return 0;
 if(!ps2_keyboard_enable())return 0;
 for(;;){
  unsigned char code=0;
  if(!next_scan(&code))return 0;
  if(code&0x80)continue;
  if(code==0xe0)continue;
  if(code==0x21){*fetch=1;return 1;}
  if(code==0x1c||code==0x01){*fetch=0;return 1;}
 }
}
#endif
