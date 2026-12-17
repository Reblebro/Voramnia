#include "wifi_credentials.h"
#include "wifi_crypto.h"

void wifi_credentials_init(struct wifi_credentials*c){
 if(!c)return;
 wifi_secure_wipe(c,sizeof *c);
 c->field=WIFI_CRED_FIELD_SSID;
}
void wifi_credentials_wipe(struct wifi_credentials*c){if(c)wifi_secure_wipe(c,sizeof *c);}
void wifi_credentials_destroy(struct wifi_credentials*c){
 if(!c)return;
 wifi_credentials_wipe(c);
}
int wifi_credentials_valid(const struct wifi_credentials*c){
 if(!c||!c->ssid_len||c->ssid_len>32||c->pass_len<8||c->pass_len>63)return 0;
 for(unsigned i=0;i<c->ssid_len;i++)if(c->ssid[i]<32||c->ssid[i]>126)return 0;
 for(unsigned i=0;i<c->pass_len;i++)if(c->pass[i]<32||c->pass[i]>126)return 0;
 return 1;
}
unsigned wifi_credentials_mask_len(const struct wifi_credentials*c){
 if(!c)return 0;
 if(c->field==WIFI_CRED_FIELD_SSID)return c->ssid_len;
 if(c->field==WIFI_CRED_FIELD_PASS)return c->pass_len;
 return c->pass_len?c->pass_len:c->ssid_len;
}
static int append(struct wifi_credentials*c,unsigned char v){
 if(v<32||v>126)return 0;
 if(c->field==WIFI_CRED_FIELD_SSID){
  if(c->ssid_len>=sizeof c->ssid)return 0;
  c->ssid[c->ssid_len++]=v;
 }else if(c->field==WIFI_CRED_FIELD_PASS){
  if(c->pass_len>=sizeof c->pass)return 0;
  c->pass[c->pass_len++]=v;
 }
 c->error=0;return 1;
}
static void backspace(struct wifi_credentials*c){
 if(c->field==WIFI_CRED_FIELD_SSID&&c->ssid_len)c->ssid[--c->ssid_len]=0;
 else if(c->field==WIFI_CRED_FIELD_PASS&&c->pass_len)c->pass[--c->pass_len]=0;
 c->error=0;
}
/* US layout set 1, keyed by make code. Zero is unsupported. */
static const char plain[59]={
 0,0,'1','2','3','4','5','6','7','8','9','0','-','=','\b',0,
 'q','w','e','r','t','y','u','i','o','p','[',']','\n',0,'a','s',
 'd','f','g','h','j','k','l',';','\'','`',0,'\\','z','x','c','v','b','n','m',',','.','/',0,
 0,0,' '};
static const char shifted[59]={
 0,0,'!','@','#','$','%','^','&','*','(',')','_','+','\b',0,
 'Q','W','E','R','T','Y','U','I','O','P','{','}','\n',0,'A','S',
 'D','F','G','H','J','K','L',':','"','~',0,'|','Z','X','C','V','B','N','M','<','>','?',0,
 0,0,' '};
enum wifi_cred_result wifi_credentials_scan(struct wifi_credentials*c,unsigned char sc){
 if(!c)return WIFI_CRED_INVALID;
 if(c->field==WIFI_CRED_FIELD_READY)return WIFI_CRED_ACCEPT;
 if(sc==0xe0){c->extended=1;return WIFI_CRED_MORE;}
 if(sc==0xe1){c->skip=5;c->extended=0;return WIFI_CRED_MORE;}
 if(c->skip){c->skip--;return WIFI_CRED_MORE;}
 const int extended=c->extended;c->extended=0;
 if(extended)return WIFI_CRED_MORE;
 if(sc==0x2a||sc==0x36){c->shift=1;return WIFI_CRED_MORE;}
 if(sc==0xaa||sc==0xb6){c->shift=0;return WIFI_CRED_MORE;}
 if(sc==0x3a){c->capslock^=1;return WIFI_CRED_MORE;}
 if(sc&0x80)return WIFI_CRED_MORE;
 if(sc==0x01){wifi_credentials_wipe(c);return WIFI_CRED_CANCEL;}
 if(sc==0x0e){backspace(c);return WIFI_CRED_MORE;}
 if(sc==0x1c){
  if(c->field==WIFI_CRED_FIELD_SSID){
   if(!c->ssid_len){c->error=1;return WIFI_CRED_INVALID;}
   c->field=WIFI_CRED_FIELD_PASS;c->error=0;return WIFI_CRED_MORE;
  }
  if(!wifi_credentials_valid(c)){c->error=1;return WIFI_CRED_INVALID;}
  c->field=WIFI_CRED_FIELD_READY;return WIFI_CRED_ACCEPT;
 }
 if(sc>=sizeof plain)return WIFI_CRED_MORE;
 char v=c->shift||c->capslock?shifted[sc]:plain[sc];
 if(!v)return WIFI_CRED_MORE;
 if(v=='\b'){backspace(c);return WIFI_CRED_MORE;}
 if(v=='\n')return WIFI_CRED_MORE;
 if(!append(c,(unsigned char)v)){c->error=1;return WIFI_CRED_INVALID;}
 return WIFI_CRED_MORE;
}
enum wifi_cred_result wifi_credentials_unicode(struct wifi_credentials*c,uint16_t ch){
 if(!c)return WIFI_CRED_INVALID;
 if(c->field==WIFI_CRED_FIELD_READY)return WIFI_CRED_ACCEPT;
 if(ch==0x1b){wifi_credentials_wipe(c);return WIFI_CRED_CANCEL;}
 if(ch==0x08||ch==0x7f){backspace(c);return WIFI_CRED_MORE;}
 if(ch=='\r'||ch=='\n'){
  if(c->field==WIFI_CRED_FIELD_SSID){
   if(!c->ssid_len){c->error=1;return WIFI_CRED_INVALID;}
   c->field=WIFI_CRED_FIELD_PASS;c->error=0;return WIFI_CRED_MORE;
  }
  if(!wifi_credentials_valid(c)){c->error=1;return WIFI_CRED_INVALID;}
  c->field=WIFI_CRED_FIELD_READY;return WIFI_CRED_ACCEPT;
 }
 if(ch<32||ch>126)return WIFI_CRED_MORE;
 if(!append(c,(unsigned char)ch)){c->error=1;return WIFI_CRED_INVALID;}
 return WIFI_CRED_MORE;
}
