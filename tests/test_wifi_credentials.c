#include "wifi_credentials.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int code_for(char c){
 const char *r1="qwertyuiop",*r2="asdfghjkl",*r3="zxcvbnm",*d="1234567890";
 const char *p;
 if(c>='A'&&c<='Z')c=(char)(c-'A'+'a');
 if((p=strchr(r1,c)))return 0x10 + (int)(p-r1);
 if((p=strchr(r2,c)))return 0x1e + (int)(p-r2);
 if((p=strchr(r3,c)))return 0x2c + (int)(p-r3);
 if((p=strchr(d,c)))return 0x02 + (int)(p-d);
 if(c=='-')return 0x0c;
 if(c==' ')return 0x39;
 assert(0);
 return 0;
}
static void press(struct wifi_credentials*c,unsigned char sc){
 (void)wifi_credentials_scan(c,sc);
 (void)wifi_credentials_scan(c,(unsigned char)(sc|0x80));
}
static void type_char(struct wifi_credentials*c,char ch){
 const int upper=ch>='A'&&ch<='Z';
 if(upper)(void)wifi_credentials_scan(c,0x2a);
 press(c,(unsigned char)code_for(ch));
 if(upper)(void)wifi_credentials_scan(c,0xaa);
}
static void type_text(struct wifi_credentials*c,const char*s){
 for(;*s;s++)type_char(c,*s);
}
static void all_zero(const void*p,size_t n){
 const uint8_t*b=p;uint8_t x=0;
 for(size_t i=0;i<n;i++)x|=b[i];
 assert(!x);
}
int main(void){
 struct wifi_credentials c;
 wifi_credentials_init(&c);
 assert(c.field==WIFI_CRED_FIELD_SSID&&!c.ssid_len&&!c.pass_len);
 /* Cancel, unsupported codes, make/break, modifiers and backspace. */
 assert(wifi_credentials_scan(&c,0x1e)==WIFI_CRED_MORE); /* break? make 'a' actually */
 assert(c.ssid_len==1);
 press(&c,0x0e);
 assert(c.ssid_len==0);
 (void)wifi_credentials_scan(&c,0xe0);
 (void)wifi_credentials_scan(&c,0x4b); /* extended key ignored */
 (void)wifi_credentials_scan(&c,0xe1);
 for(int i=0;i<5;i++)(void)wifi_credentials_scan(&c,0x1d);
 assert(!c.ssid_len);
 assert(wifi_credentials_scan(&c,0x1c)==WIFI_CRED_INVALID&&c.error);
 assert(c.ssid_len==0);
 /* Refuse an overlong SSID. */
 for(int i=0;i<32;i++)press(&c,0x1e); /* a... */
 assert(c.ssid_len==32);
 assert(wifi_credentials_scan(&c,0x1e)==WIFI_CRED_INVALID);
 press(&c,0x0e);
 assert(c.error==0);
 /* Escape cancels immediately. */
 assert(wifi_credentials_scan(&c,0x01)==WIFI_CRED_CANCEL);
 /* Build the real fixture SSID and passphrase through PS/2 set 1. */
 wifi_credentials_init(&c);
 type_text(&c,"VORA-TEST");
 assert(c.ssid_len==9&&!memcmp(c.ssid,"VORA-TEST",9));
 assert(wifi_credentials_mask_len(&c)==9);
 assert(wifi_credentials_scan(&c,0x1c)==WIFI_CRED_MORE&&c.field==WIFI_CRED_FIELD_PASS);
 type_text(&c,"short");
 assert(wifi_credentials_scan(&c,0x1c)==WIFI_CRED_INVALID&&c.error);
 for(int i=0;i<5;i++)press(&c,0x0e);
 assert(c.pass_len==0);
 /* Caps lock and shift both affect letters; uppercase is intentional. */
 press(&c,0x3a);
 press(&c,(unsigned char)code_for('x'));
 assert(c.pass_len==1&&c.pass[0]=='X');
 press(&c,0x3a);
 press(&c,0x0e);
 type_text(&c,"correct-horse-battery");
 assert(c.pass_len==21);
 assert(wifi_credentials_scan(&c,0x1c)==WIFI_CRED_ACCEPT);
 assert(c.field==WIFI_CRED_FIELD_READY);
 assert(wifi_credentials_valid(&c));
 assert(wifi_credentials_mask_len(&c)==21);
 assert(wifi_credentials_scan(&c,0x1e)==WIFI_CRED_ACCEPT); /* no edits after ready */
 wifi_credentials_destroy(&c);
 all_zero(&c,sizeof c);
 /* Wipe is explicit and removes both fields. */
 wifi_credentials_init(&c);
 type_text(&c,"ABC");
 assert(wifi_credentials_scan(&c,0x01)==WIFI_CRED_CANCEL);
 all_zero(&c,sizeof c);
 /* Validation rejects control bytes and short passphrases. */
 struct wifi_credentials bad={0};
 bad.field=WIFI_CRED_FIELD_READY;bad.ssid_len=1;bad.ssid[0]=0x1f;
 assert(!wifi_credentials_valid(&bad));
 bad.ssid[0]='a';bad.pass_len=7;memcpy(bad.pass,"1234567",7);
 assert(!wifi_credentials_valid(&bad));
 bad.pass_len=8;memcpy(bad.pass,"12345678",8);
 assert(wifi_credentials_valid(&bad));
 /* UEFI console input uses Unicode characters, not PS/2 scan codes. */
 wifi_credentials_init(&c);
 for(const char*s="VORA-TEST";*s;s++)
  assert(wifi_credentials_unicode(&c,(uint16_t)(unsigned char)*s)==WIFI_CRED_MORE);
 assert(c.ssid_len==9&&!memcmp(c.ssid,"VORA-TEST",9));
 assert(wifi_credentials_unicode(&c,0x263a)==WIFI_CRED_MORE); /* non-ASCII ignored */
 assert(wifi_credentials_unicode(&c,0x7f)==WIFI_CRED_MORE); /* DEL backspace */
 assert(c.ssid_len==8);
 assert(wifi_credentials_unicode(&c,'T')==WIFI_CRED_MORE);
 assert(wifi_credentials_unicode(&c,'\r')==WIFI_CRED_MORE&&c.field==WIFI_CRED_FIELD_PASS);
 for(const char*s="short";*s;s++)wifi_credentials_unicode(&c,(uint16_t)(unsigned char)*s);
 assert(wifi_credentials_unicode(&c,'\r')==WIFI_CRED_INVALID&&c.error);
 for(int i=0;i<5;i++)assert(wifi_credentials_unicode(&c,0x08)==WIFI_CRED_MORE);
 assert(c.pass_len==0&&!c.error);
 for(const char*s="correct-horse-battery";*s;s++)
  wifi_credentials_unicode(&c,(uint16_t)(unsigned char)*s);
 assert(wifi_credentials_unicode(&c,'\r')==WIFI_CRED_ACCEPT);
 assert(c.field==WIFI_CRED_FIELD_READY&&wifi_credentials_valid(&c));
 assert(wifi_credentials_unicode(&c,'x')==WIFI_CRED_ACCEPT);
 wifi_credentials_destroy(&c);
 all_zero(&c,sizeof c);
 wifi_credentials_init(&c);
 for(const char*s="AB";*s;s++)wifi_credentials_unicode(&c,(uint16_t)(unsigned char)*s);
 assert(wifi_credentials_unicode(&c,0x1b)==WIFI_CRED_CANCEL);
 all_zero(&c,sizeof c);
 puts("PASS: local masked PS/2 and UEFI Unicode credentials, validation, cancel, overflow and secure wipe");
 return 0;
}
