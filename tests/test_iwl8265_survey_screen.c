#include "graphics.h"
#include "native_init_trial.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { WIDTH=880, HEIGHT=540 };
static uint32_t fb[WIDTH*HEIGHT];

int main(int argc,char **argv){
 const struct boot_info b={
  .framebuffer=(uintptr_t)fb,.framebuffer_size=sizeof fb,
  .width=WIDTH,.height=HEIGHT,.stride=WIDTH,.format=1
 };
 struct native_init_report r={
  .pci=IWL_NATIVE_WINDOW_READY,.dma=DMAR_IDENTITY,
#ifdef VORAMNIA_8265_CONTINUE_LAB
  .stage=IWL_LINK_SURVEY,
#else
  .stage=IWL_LINK_WAIT_REPLY,
#endif
  .timer=WIFI_TIME_PM,.result=IWL_BOOT_SURVEY_READY,
  .ran=1,.chunks=10,.transfer=IWL_FH_SECTION,.observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN,
  .networks={.count=2,.name={"Voramnia Lab","Guest-2.4"}}
 };
 draw_native_init(&b,&r);
 const unsigned x=(WIDTH-680)/2+252,y=(HEIGHT-414)/2+208;
 /* Each lower-case letter must paint its own cell, preserving exact SSID
    case and punctuation rather than silently drawing blanks. */
 for(unsigned letter=0;letter<8;letter++){
  unsigned painted=0;
  for(unsigned j=0;j<14;j++)for(unsigned i=0;i<10;i++)
   if(fb[(y+j)*WIDTH+x+letter*12+i]==0xe5e8f6)painted++;
  assert(painted);
 }
 char qr[INIT_REPORT_LEN];native_init_text(&r,qr);
#ifdef VORAMNIA_8265_CONTINUE_LAB
 assert(strstr(qr,"VORA-INIT6 T=39")&&strstr(qr," L=25 ")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
#elif defined(VORAMNIA_8265_BRIDGE_IRQ_LAB)
 assert(strstr(qr,"VORA-INIT6 T=38")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
#elif defined(VORAMNIA_8265_FIXED_SLOT_LAB)
 assert(strstr(qr,"VORA-INIT6 T=36")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
#elif defined(VORAMNIA_8265_ROUTE_DETAIL_LAB)
 assert(strstr(qr,"VORA-INIT6 T=35")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
#else
 assert(strstr(qr,"VORA-INIT6 T=34")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
#endif
 if(argc>1){
  FILE*out=fopen(argv[1],"wb");assert(out);
  fprintf(out,"P6\n%u %u\n255\n",WIDTH,HEIGHT);
  for(unsigned i=0;i<WIDTH*HEIGHT;i++){
   const uint32_t px=fb[i];
   const unsigned char pixel[]={px>>16,px>>8,px};
   assert(fwrite(pixel,1,3,out)==3);
  }
  assert(!fclose(out));
 }
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 r=(struct native_init_report){.pci=IWL_NATIVE_WINDOW_READY,.dma=DMAR_IDENTITY,
    .stage=IWL_LINK_ROUTE,.timer=WIFI_TIME_PM,.result=IWL_BOOT_START_FAILED,
    .ran=1,.route=IWL_ROUTE_REFUSED,.route_detail=IWL_ROUTE_ROOT_EVENTS};
 draw_native_init(&b,&r);
 native_init_text(&r,qr);
#ifdef VORAMNIA_8265_CONTINUE_LAB
 r.route_detail=IWL_ROUTE_IRQ_PENDING;
 draw_native_init(&b,&r);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=19 A=04 R=01 C=00 X=22 F=00 E=00 H=00 J=0000000003")==0);
 assert(strcmp(native_init_screen_detail(&r),"LEGACY INTERRUPT ALREADY PENDING")==0);
#elif defined(VORAMNIA_8265_BRIDGE_IRQ_LAB)
 r.route_detail=IWL_ROUTE_IRQ_PENDING;
 draw_native_init(&b,&r);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=38 P=10 D=01 L=19 A=04 R=01 C=00 X=22 F=00 E=00 H=00 J=0000000003")==0);
#elif defined(VORAMNIA_8265_FIXED_SLOT_LAB)
 r.route_detail=IWL_ROUTE_SLOT_HOTPLUG;
 draw_native_init(&b,&r);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=36 P=10 D=01 L=19 A=04 R=01 C=00 X=18 F=00 E=00 H=00 J=0000000003")==0);
#else
 assert(strcmp(qr,"VORA-INIT6 T=35 P=10 D=01 L=19 A=04 R=01 C=00 X=12 F=00 E=00 H=00 J=0000000003")==0);
#endif
 unsigned pixels=0;
 for(unsigned j=(HEIGHT-414)/2+200;j<(HEIGHT-414)/2+210;j++)
  for(unsigned i=x;i<x+240;i++)if(fb[j*WIDTH+i]==0xeef6fa) pixels++;
 assert(pixels>100);
 puts("PASS: route rejection reaches the real display and the bounded offline report");
#endif
#ifdef VORAMNIA_8265_CONTINUE_LAB
 /* Lab 39 continues through the post-ALIVE stages and reports the first
    failing stage without changing the link state used by the guards. */
 const struct {enum iwl8265_boot_result result;enum iwl8265_link_stage stage;} mapped[]={
  {IWL_BOOT_BOARD_READY,IWL_LINK_COMMAND},
  {IWL_BOOT_COMMAND_FAILED,IWL_LINK_COMMAND},
  {IWL_BOOT_COMMAND_TIMEOUT,IWL_LINK_COMMAND},
  {IWL_BOOT_BAD_BOARD,IWL_LINK_COMMAND},
  {IWL_BOOT_CALIBRATED,IWL_LINK_CALIBRATION},
  {IWL_BOOT_CAL_FAILED,IWL_LINK_CALIBRATION},
  {IWL_BOOT_CAL_TIMEOUT,IWL_LINK_CALIBRATION},
  {IWL_BOOT_RT_REPLAYED,IWL_LINK_RUNTIME},
  {IWL_BOOT_RT_TIMEOUT,IWL_LINK_RUNTIME},
  {IWL_BOOT_RT_FAILED,IWL_LINK_RUNTIME},
  {IWL_BOOT_SURVEY_READY,IWL_LINK_SURVEY},
  {IWL_BOOT_SURVEY_FAILED,IWL_LINK_SURVEY},
  {IWL_BOOT_SURVEY_TIMEOUT,IWL_LINK_SURVEY}
 };
 for(unsigned i=0;i<sizeof mapped/sizeof mapped[0];i++)
  assert(native_init_stage_for_result(mapped[i].result,IWL_LINK_RX_POINTERS)==mapped[i].stage);
 assert(native_init_stage_for_result(IWL_BOOT_ALIVE_TIMEOUT,IWL_LINK_WAIT_REPLY)==IWL_LINK_WAIT_REPLY);
 assert(native_init_stage_for_result(IWL_BOOT_RT_NO_ALIVE,IWL_LINK_WAIT_REPLY)==IWL_LINK_WAIT_REPLY);
 assert(native_init_stage_for_result(IWL_BOOT_TRANSFER_FAILED,IWL_LINK_UPLOAD)==IWL_LINK_UPLOAD);
 struct native_init_report f={.pci=IWL_NATIVE_WINDOW_READY,.dma=DMAR_IDENTITY,
  .timer=WIFI_TIME_PM,.ran=1,.chunks=11,.transfer=IWL_FH_SECTION,
  .observations=IWL_FH_DOORBELL|IWL_FH_CSR_SEEN};
 f.result=IWL_BOOT_COMMAND_FAILED;f.stage=native_init_stage_for_result(f.result,IWL_LINK_WAIT_REPLY);
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=22 A=13 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"INIT BOARD COMMANDS")==0);
 f.result=IWL_BOOT_CAL_TIMEOUT;f.stage=native_init_stage_for_result(f.result,IWL_LINK_WAIT_REPLY);
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=23 A=18 R=01 C=11 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"INIT RADIO CALIBRATION")==0);
 f.chunks=10;f.result=IWL_BOOT_RT_TIMEOUT;f.stage=native_init_stage_for_result(f.result,IWL_LINK_WAIT_REPLY);
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=24 A=20 R=01 C=10 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"REGULAR FIRMWARE")==0);
 f.result=IWL_BOOT_SURVEY_TIMEOUT;f.stage=native_init_stage_for_result(f.result,IWL_LINK_WAIT_REPLY);
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=25 A=25 R=01 C=10 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"PASSIVE WI-FI SURVEY")==0);
 f.result=IWL_BOOT_RT_NO_ALIVE;f.stage=native_init_stage_for_result(f.result,IWL_LINK_WAIT_REPLY);
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=13 A=21 R=01 C=10 X=17 F=03 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"WAITING FOR ALIVE")==0);
 f.chunks=0;f.transfer=IWL_FH_NONE;f.observations=0;
 f.result=IWL_BOOT_START_FAILED;f.stage=IWL_LINK_SCHEDULER;
 draw_native_init(&b,&f);native_init_text(&f,qr);
 assert(strcmp(qr,"VORA-INIT6 T=39 P=10 D=01 L=21 A=04 R=01 C=00 X=00 F=00 E=00 H=00 J=0000000000")==0);
 assert(strcmp(native_init_screen_detail(&f),"TX SCHEDULER GATE")==0);
 f.result=IWL_BOOT_QUARANTINED;
 assert(strcmp(native_init_screen_detail(&f),"SAFE SHUTDOWN NOT VERIFIED")==0);
 puts("PASS: Lab 39 maps and displays each exact continuation stage and preserves the T=39 report");
#endif
 puts("PASS: actual Voramnia network panel preserves displayed SSID case without putting names in the QR report");
}
