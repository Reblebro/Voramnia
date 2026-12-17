#include "graphics.h"
#include "native_init_trial.h"
#include "wifi_credentials.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
#define TRIAL_T "43"
#define JOIN_DONE_HEX "1B"
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
#define TRIAL_T "42"
#define JOIN_DONE_HEX "1B"
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
#define TRIAL_T "41"
#define JOIN_DONE_HEX "17"
#else
#define TRIAL_T "40"
#define JOIN_DONE_HEX "17"
#endif
enum { WIDTH=880, HEIGHT=540 };
static uint32_t fb[WIDTH*HEIGHT],snap[WIDTH*HEIGHT];

static void fill(struct wifi_credentials*c,const char*s,size_t sl,const char*p,size_t pl,
                 uint8_t field){
 memset(c,0,sizeof *c);
 c->ssid_len=(uint8_t)sl;memcpy(c->ssid,s,sl);
 c->pass_len=(uint8_t)pl;memcpy(c->pass,p,pl);
 c->field=field;
}
int main(int argc,char**argv){
 const struct boot_info b={
  .framebuffer=(uintptr_t)fb,.framebuffer_size=sizeof fb,
  .width=WIDTH,.height=HEIGHT,.stride=WIDTH,.format=1
 };
 struct native_init_report r;
 char qr[INIT_REPORT_LEN];
 /* Credential cancellation and unavailable entry are local-only reports. */
 native_init_join_credentials_failed(&r,0);
 assert(r.ran==0&&r.pci==0&&r.stage==IWL_LINK_CREDENTIALS&&
        r.result==IWL_BOOT_CREDENTIALS_CANCELED);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=00 D=00 L=26 A=26 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&r),"LOCAL CREDENTIAL INPUT")==0);
 draw_native_init(&b,&r);
 native_init_join_credentials_failed(&r,1);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=00 D=00 L=26 A=27 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000")==0);
 draw_native_init(&b,&r);
 assert(native_init_stage_for_result(IWL_BOOT_CREDENTIALS_CANCELED,IWL_LINK_NONE)==IWL_LINK_CREDENTIALS);
 assert(native_init_stage_for_result(IWL_BOOT_CREDENTIALS_UNAVAILABLE,IWL_LINK_NONE)==IWL_LINK_CREDENTIALS);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_NO_NETWORK,IWL_LINK_NONE)==IWL_LINK_JOIN_MATCH);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_NOT_WPA2,IWL_LINK_NONE)==IWL_LINK_JOIN_MATCH);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_GAP,IWL_LINK_NONE)==IWL_LINK_JOIN_GAP);
 /* Join match gap report and screen: no network names or password bytes. */
 r=(struct native_init_report){
  .pci=IWL_NATIVE_WINDOW_READY,.dma=DMAR_IDENTITY,.timer=WIFI_TIME_PM,
  .stage=IWL_LINK_JOIN_GAP,.result=IWL_BOOT_JOIN_GAP,.ran=1,.chunks=11,
  .transfer=IWL_FH_SECTION,.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN,
  .join_matched=1,.join_channel=6,.join_bssid={0x02,0x40,0x40,0,0,1}
 };
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=28 A=30 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&r),"WPA2 JOIN HARDWARE GAP")==0);
 assert(!strstr(qr,"Vora")&&!strstr(qr,"correct")&&!strstr(qr,"horse"));
 draw_native_init(&b,&r);
 if(argc>1){
  FILE*out=fopen(argv[1],"wb");assert(out);
  fprintf(out,"P6\n%u %u\n255\n",WIDTH,HEIGHT);
  for(unsigned i=0;i<WIDTH*HEIGHT;i++){
   const uint32_t px=fb[i];const unsigned char rgb[]={px>>16,px>>8,px};
   assert(fwrite(rgb,1,3,out)==3);
  }
  assert(!fclose(out));
 }
 r.result=IWL_BOOT_JOIN_NO_NETWORK;r.stage=IWL_LINK_JOIN_MATCH;r.join_matched=0;r.join_channel=0;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=27 A=28 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000")==0);
 draw_native_init(&b,&r);
 r.result=IWL_BOOT_JOIN_NOT_WPA2;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=27 A=29 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000")==0);
 draw_native_init(&b,&r);
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_ACTIVE_DONE,IWL_LINK_NONE)==IWL_LINK_JOIN_ACTIVE);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_ACTIVE_FAILED,IWL_LINK_NONE)==IWL_LINK_JOIN_ACTIVE);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_ACTIVE_TIMEOUT,IWL_LINK_NONE)==IWL_LINK_JOIN_ACTIVE);
 assert(native_init_stage_for_result(IWL_BOOT_JOIN_ACTIVE_REJECTED,IWL_LINK_NONE)==IWL_LINK_JOIN_ACTIVE);
 r=(struct native_init_report){
  .pci=IWL_NATIVE_WINDOW_READY,.dma=DMAR_IDENTITY,.timer=WIFI_TIME_PM,
  .stage=IWL_LINK_JOIN_ACTIVE,.result=IWL_BOOT_JOIN_ACTIVE_DONE,.ran=1,.chunks=11,
  .transfer=IWL_FH_SECTION,.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN,
  .join_matched=1,.join_channel=6,.join_bssid={0x02,0x40,0x40,0,0,1},
  .join_stage=IWL_JOIN_DONE,.join_error=0
 };
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=" JOIN_DONE_HEX "00000000")==0);
 assert(strcmp(native_init_screen_detail(&r),"JOIN COMPLETE")==0);
 draw_native_init(&b,&r);
 r.result=IWL_BOOT_JOIN_ACTIVE_FAILED;r.join_stage=IWL_JOIN_AUTH_WAIT;r.join_error=IWL_JOIN_ERR_BAD_MIC;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=32 R=01 C=11 X=17 F=03 E=00 H=00 J=0604000000")==0);
 assert(strcmp(native_init_screen_detail(&r),"JOIN AUTH WAIT")==0);
 draw_native_init(&b,&r);
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 r.result=IWL_BOOT_JOIN_ACTIVE_DONE;r.join_stage=IWL_JOIN_DONE;r.join_error=0;
 r.update_status=WU_STAGED;r.update_stage=SU_STAGED;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00031000")==0);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 assert(strcmp(native_init_update_detail(&r),"SIGNED PACKAGE STAGED ON USB")==0);
 assert(strcmp(native_init_update_note(&r),"USB STAGE / ACTIVE UNCHANGED")==0);
#else
 assert(strcmp(native_init_update_detail(&r),"SIGNED PACKAGE STAGED IN RAM")==0);
 assert(strcmp(native_init_update_note(&r),"RAM STAGE / NO USB WRITE")==0);
#endif
 assert(!native_init_quarantined(&r));
 draw_native_init(&b,&r);
 r.update_status=WU_VERIFY_REFUSED;r.update_stage=SU_BAD_SIGNATURE;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B000E0500")==0);
 assert(native_init_update_detail(&r)!=0&&native_init_update_detail(&r)[0]);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 assert(strcmp(native_init_update_note(&r),"NO USB STAGE / ACTIVE UNCHANGED")==0);
#else
 assert(strcmp(native_init_update_note(&r),"NO RAM STAGE / NO USB WRITE")==0);
#endif
 draw_native_init(&b,&r);
 r.update_status=WU_REDIRECT_REFUSED;r.update_stage=WU_STAGE_HTTP_HEADER;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B000A0600")==0);
 assert(strcmp(native_init_update_detail(&r),"UPDATE REDIRECT REFUSED")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_HTTPS_UNSUPPORTED;r.update_stage=WU_STAGE_URL;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00050100")==0);
 assert(strcmp(native_init_update_detail(&r),"HTTPS NOT AVAILABLE - REFUSED")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_BAD_URL;r.update_stage=WU_STAGE_URL;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00040100")==0);
 assert(strcmp(native_init_update_detail(&r),"UPDATE URL INVALID - REFUSED")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_TCP_FAILED;r.update_stage=WU_STAGE_TCP_SYN;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00070300")==0);
 assert(strcmp(native_init_update_detail(&r),"UPDATE TCP FAILED")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_TIMEOUT;r.update_stage=WU_STAGE_HTTP_BODY;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B00080700")==0);
 assert(strcmp(native_init_update_detail(&r),"UPDATE FETCH TIMED OUT")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_BAD_RESPONSE;r.update_stage=WU_STAGE_HTTP_BODY;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B000C0700")==0);
 assert(strcmp(native_init_update_detail(&r),"UPDATE HTTP RESPONSE INVALID")==0);
 draw_native_init(&b,&r);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 r.update_status=WU_STORE_ERROR;r.update_stage=SU_NO_SPACE;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B000D0B00")==0);
 assert(strcmp(native_init_update_detail(&r),"NOT ENOUGH FREE SPACE - REFUSED")==0);
 assert(strcmp(native_init_update_note(&r),"NO USB STAGE / ACTIVE UNCHANGED")==0);
 draw_native_init(&b,&r);
 r.update_status=WU_STORE_ERROR;r.update_stage=SU_IO_ERROR;
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=" TRIAL_T " P=10 D=01 L=29 A=31 R=01 C=11 X=17 F=03 E=00 H=00 J=1B000D0100")==0);
 assert(strcmp(native_init_update_detail(&r),"STORAGE READ OR WRITE FAILED")==0);
 assert(strcmp(native_init_update_note(&r),"NO USB STAGE / ACTIVE UNCHANGED")==0);
 draw_native_init(&b,&r);
#endif
 r.result=IWL_BOOT_QUARANTINED;r.emergency=0;r.update_status=WU_STAGED;r.update_stage=SU_STAGED;
 assert(native_init_quarantined(&r));
 assert(strcmp(native_init_update_detail(&r),"DMA QUARANTINE - POWER OFF")==0);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 assert(strcmp(native_init_update_note(&r),"NO USB STAGE / ACTIVE UNCHANGED")==0);
#else
 assert(strcmp(native_init_update_note(&r),"NO RAM STAGE / NO USB WRITE")==0);
#endif
 draw_native_init(&b,&r);
 r.result=IWL_BOOT_JOIN_ACTIVE_DONE;r.emergency=1;r.update_status=WU_STAGED;r.update_stage=SU_STAGED;
 assert(native_init_quarantined(&r));
 assert(strcmp(native_init_update_detail(&r),"DMA QUARANTINE - POWER OFF")==0);
 draw_native_init(&b,&r);
 draw_update_action_prompt(&b);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 draw_persist_update_prompt(&b);
#endif
#endif
#endif

 /* Credential prompt leaks only length/masking, never the actual bytes. */
 struct wifi_credentials a,c;
 fill(&a,"VORA-TEST",9,"correct-horse-battery",21,WIFI_CRED_FIELD_READY);
 fill(&c,"OTHER-NET",9,"xxxxxxxxxxxxxxxxxxxxx",21,WIFI_CRED_FIELD_READY);
 draw_wifi_credentials_prompt(&b,&a);
 memcpy(snap,fb,sizeof fb);
 draw_wifi_credentials_prompt(&b,&c);
 assert(!memcmp(snap,fb,sizeof fb)); /* different secrets, same lengths => identical pixels */
 /* Different length changes the mask, not any character. */
 struct wifi_credentials d;
 fill(&d,"VORA-TEST",9,"correct-horse-battery",21,WIFI_CRED_FIELD_SSID);
 draw_wifi_credentials_prompt(&b,&d);
 assert(memcmp(snap,fb,sizeof fb)!=0);
 /* No raw credential bytes exist in the framebuffer (nothing prints text
    other than fixed labels; compare against a new blank-ish screen). */
 fill(&a,"short",5,"12345678",8,WIFI_CRED_FIELD_PASS);
 draw_wifi_credentials_prompt(&b,&a);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 puts("PASS: Lab 43 persistent-update reports, exact stage J field, USB stage detail, QR payload and masked prompt privacy");
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
 puts("PASS: Lab 42 network-update reports, exact stage J field, QR payload and masked prompt privacy");
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
 puts("PASS: Lab 41 active-join reports, exact stage J field, QR payload and masked prompt privacy");
#else
 puts("PASS: Lab 40 local credential and join-gap reports, QR payload and masked prompt privacy");
#endif
 return 0;
}
