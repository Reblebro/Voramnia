#include "iwl8265_probe.h"
#include "report_qr.h"

/* Optional child of the offline chooser. No disk, NVRAM, networking, device
 * reset, RF activity, firmware upload or DMA. Never the default boot entry. */
static void say(struct system_table*s,const uint16_t*text){
 if(s->conout&&s->conout->output)s->conout->output(s->conout,text);
}

static const uint16_t*clock_label(enum iwl8265_clock_result r){
 switch(r){
 case IWL_CLOCK_READY:return L"8265 CLOCK READY.\r\n";
 case IWL_CLOCK_TIMEOUT:return L"8265 CLOCK DID NOT BECOME READY.\r\n";
 case IWL_CLOCK_NOT_FOUND:return L"NO INTEL 8265 CARD FOUND.\r\n";
 case IWL_CLOCK_MULTIPLE:return L"MORE THAN ONE 8265; NOT TOUCHED.\r\n";
 case IWL_CLOCK_DRIVER_BOUND:return L"SAFE RELEASE PRECHECK DID NOT PASS.\r\n";
 case IWL_CLOCK_CLEANUP:return L"RELEASE OR CLEANUP COULD NOT BE VERIFIED.\r\n";
 case IWL_CLOCK_NO_BAR:return L"NO VALID MEMORY BAR; NO CLOCK WRITE.\r\n";
 case IWL_CLOCK_NO_MMIO:return L"CLOCK REGISTER ACCESS FAILED.\r\n";
 case IWL_CLOCK_MASTER_ENABLED:return L"BUS MASTER ENABLED; CLOCK ATTEMPT REFUSED.\r\n";
 case IWL_CLOCK_MAC_BUSY:return L"MAC BUSY; CLOCK ATTEMPT REFUSED.\r\n";
 case IWL_CLOCK_CLAIM_FAILED:return L"COULD NOT CLAIM THE SAME DEVICE.\r\n";
 default:return L"CLOCK TEST UNAVAILABLE.\r\n";
 }
}

static int draw_report(struct system_table*s,const char*data,size_t length){
 static struct guid gop_id={0x9042a9de,0x23dc,0x4a38,{0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
 struct gop*p=0;
 if(!s->boot->fn[37]||((locate_fn)s->boot->fn[37])(&gop_id,0,(void**)&p)!=0||
    !p||!p->mode||!p->mode->base||!p->mode->info)return 0;
 const struct mode_info*f=p->mode->info;
 if(f->width<640||f->height<480||f->width>16384||f->height>16384||
    f->format>1||f->stride<f->width||
    (uint64_t)f->stride*f->height*4>p->mode->size||
    p->mode->size>UINT64_MAX-p->mode->base)return 0;
 struct report_qr q;
 if(!report_qr_encode(&q,data,length))return 0;
 enum { QUIET=4, SCALE=6, SIDE=(REPORT_QR_SIDE+2*QUIET)*SCALE };
 unsigned x0=f->width-SIDE-24,y0=f->height-SIDE-24;
 volatile uint32_t*fb=(volatile uint32_t*)(uintptr_t)p->mode->base;
 for(unsigned y=0;y<SIDE;y++)for(unsigned x=0;x<SIDE;x++){
  unsigned row=y/SCALE,col=x/SCALE;
  int dark=row>=QUIET&&row<QUIET+REPORT_QR_SIDE&&col>=QUIET&&col<QUIET+REPORT_QR_SIDE&&
           (q.cells[row-QUIET][col-QUIET]&1);
  fb[(size_t)(y0+y)*f->stride+x0+x]=dark?0:0x00ffffff;
 }
 return 1;
}

status efi_main(handle image,struct system_table*s){
 if(!s||!s->boot)return EFI_INVALID_PARAMETER;
 say(s,L"\r\nVORAMNIA TRIAL 11: ONE-BOOT 8265 CLOCK TEST\r\n");
 say(s,L"If this stops responding, power off. Trial 10 is the default next boot.\r\n");
 enum iwl8265_stop_result stop;
 enum iwl8265_clock_result result=efi_iwl8265_boot_clock_once(image,s,&stop);
 say(s,clock_label(result));
 say(s,L"NO NETWORK. Report: scan QR or photograph this screen.\r\n");
 char msg[]="VORA-WIFI2 T=11 H=00 R=00";
 msg[19]=(char)('0'+stop);
 msg[23]=(char)('0'+result/10);msg[24]=(char)('0'+result%10);
 uint16_t line[sizeof msg+2];
 for(size_t i=0;i<sizeof msg-1;i++)line[i]=(uint16_t)(unsigned char)msg[i];
 line[sizeof msg-1]='\r';line[sizeof msg]='\n';line[sizeof msg+1]=0;
 say(s,line);
 say(s,L"Power off and start again to return to Trial 10.\r\n");
 (void)draw_report(s,msg,sizeof msg-1);
 /* Even success does not make this boot safe to hand to another desktop. */
 for(;;){
  if(s->boot->fn[28])((status(*)(size_t))s->boot->fn[28])(100000);
  else __asm__ volatile("pause");
 }
}
