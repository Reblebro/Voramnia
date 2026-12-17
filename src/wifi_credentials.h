#ifndef VORAMNIA_WIFI_CREDENTIALS_H
#define VORAMNIA_WIFI_CREDENTIALS_H
#include <stddef.h>
#include <stdint.h>

enum wifi_cred_result { WIFI_CRED_MORE, WIFI_CRED_ACCEPT, WIFI_CRED_CANCEL, WIFI_CRED_INVALID };
struct wifi_credentials {
 uint8_t ssid[32],pass[63];
 uint8_t ssid_len,pass_len,field,shift,capslock,extended,skip,error;
};
enum { WIFI_CRED_FIELD_SSID=1, WIFI_CRED_FIELD_PASS=2, WIFI_CRED_FIELD_READY=3 };
void wifi_credentials_init(struct wifi_credentials*);
/* Feed one PS/2 set-1 scan code including make/break and modifier codes.
 * Returns an event; credentials are only accepted after local confirmation. */
enum wifi_cred_result wifi_credentials_scan(struct wifi_credentials*,unsigned char);
/* Feed one UEFI console Unicode character. Escape cancels and wipes. */
enum wifi_cred_result wifi_credentials_unicode(struct wifi_credentials*,uint16_t);
int wifi_credentials_valid(const struct wifi_credentials*);
unsigned wifi_credentials_mask_len(const struct wifi_credentials*);
void wifi_credentials_wipe(struct wifi_credentials*);
void wifi_credentials_destroy(struct wifi_credentials*);
#endif
