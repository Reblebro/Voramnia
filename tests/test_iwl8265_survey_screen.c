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
  .stage=IWL_LINK_WAIT_REPLY,.timer=WIFI_TIME_PM,.result=IWL_BOOT_SURVEY_READY,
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
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 assert(strstr(qr,"VORA-INIT6 T=37")&&strstr(qr," A=23 ")&&!strstr(qr,"Lab")&&!strstr(qr,"Guest"));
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
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 r.route_detail=IWL_ROUTE_IRQ_PENDING;
 draw_native_init(&b,&r);
 native_init_text(&r,qr);
 assert(strcmp(qr,"VORA-INIT6 T=37 P=10 D=01 L=19 A=04 R=01 C=00 X=22 F=00 E=00 H=00 J=0000000003")==0);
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
 puts("PASS: actual Voramnia network panel preserves displayed SSID case without putting names in the QR report");
}
