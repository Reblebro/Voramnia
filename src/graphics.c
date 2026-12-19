#include "graphics.h"
#include "notes_font.h"
#ifdef VORAMNIA_8265_INIT_TRIAL
#include "native_init_trial.h"
#endif
#ifdef VORAMNIA_8265_JOIN_LAB
#include "wifi_credentials.h"
#endif
#ifdef VORAMNIA_NATIVE_8265_TRIAL
#include "native_wifi_trial.h"
#endif
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
#include "dmar_native_preflight.h"
#endif
#if defined(VORAMNIA_USB_TRIAL) || defined(VORAMNIA_FIRMWARE_DESKTOP)
#include "report_qr.h"
#endif
/* Original 5x7 uppercase glyphs, one 5-bit row per byte. */
static const uint8_t letters[36][7]={
{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14}};
static const struct boot_info* fb;
#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "iwl8265_probe.h"
static unsigned firmware_status;
static uint32_t*composite;
static unsigned composite_stride;
void graphics_firmware_buffer(uint32_t*buffer,unsigned stride){
 composite=buffer;composite_stride=stride;
}
#define TRIAL_TAG "10"
#else
#define TRIAL_TAG "5"
#endif
static int cx0,cy0,cx1,cy1;
static uint64_t writes;
uint64_t graphics_writes(void){return writes;}
static uint32_t chan(uint32_t v,uint32_t m){unsigned s=0;while(!(m&1)){m>>=1;s++;}return (uint32_t)(((uint64_t)v*m+127)/255)<<s;}
static uint32_t pixel(uint32_t c){uint32_t r=c>>16&255,g=c>>8&255,b=c&255;if(fb->format==0)return r|(g<<8)|(b<<16);if(fb->format==1)return c;return chan(r,fb->red)|chan(g,fb->green)|chan(b,fb->blue);}
static void rect(int x,int y,int w,int h,uint32_t c){
 if(x<cx0){w+=x-cx0;x=cx0;}if(y<cy0){h+=y-cy0;y=cy0;}
 if(x+w>cx1)w=cx1-x;
 if(y+h>cy1)h=cy1-y;
 if(w<=0||h<=0)return;
 writes+=(uint64_t)w*h;
 uint32_t p=pixel(c);
 volatile uint32_t*base=(volatile uint32_t*)(uintptr_t)fb->framebuffer;
 unsigned stride=fb->stride;
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(composite){base=composite;stride=composite_stride;}
#endif
 for(int j=0;j<h;j++){volatile uint32_t*q=base+(size_t)(y+j)*stride+x;for(int i=0;i<w;i++)q[i]=p;}
}
static void text(int x,int y,const char*s,int z,uint32_t c){for(;*s;s++,x+=6*z){int k=*s>='A'&&*s<='Z'?*s-'A':*s>='0'&&*s<='9'?*s-'0'+26:-1;if(k>=0){for(int j=0;j<7;j++)for(int i=0;i<5;i++)if(letters[k][j]&(16>>i))rect(x+i*z,y+j*z,z,z,c);}else if(*s=='.')rect(x+2*z,y+6*z,z,z,c);else if(*s==','){rect(x+2*z,y+5*z,z,2*z,c);rect(x+z,y+6*z,z,z,c);}else if(*s=='-')rect(x+z,y+3*z,3*z,z,c);else if((unsigned char)*s==39){rect(x+2*z,y,z,2*z,c);rect(x+z,y+2*z,z,z,c);}else if(*s=='"'){rect(x+z,y,z,2*z,c);rect(x+3*z,y,z,2*z,c);}else if(*s==':'){rect(x+2*z,y+2*z,z,z,c);rect(x+2*z,y+5*z,z,z,c);}else if(*s=='/')for(int i=0;i<5;i++)rect(x+(4-i)*z,y+(i+1)*z,z,z,c);}}
static void number(int x,int y,unsigned n,uint32_t c){char s[12];int i=0;do{s[i++]=(char)('0'+n%10);n/=10;}while(n);for(int j=0;j<i/2;j++){char t=s[j];s[j]=s[i-j-1];s[i-j-1]=t;}s[i]=0;text(x,y,s,2,c);}
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
void draw_dmar_preflight(const struct boot_info*b,const struct dmar_preflight_report*s){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-580)/2,y=(cy1-390)/2;
 rect(0,0,cx1,cy1,0x0b1320);
 rect(x,y,580,390,0x7ca8df);
 rect(x+1,y+1,578,388,0x151e31);
 rect(x+1,y+1,578,44,0x254066);
 text(x+20,y+15,"VORAMNIA TRIAL 13",2,0xffffff);
 text(x+20,y+65,"FIRMWARE TRANSFER PREFLIGHT",2,0xa9d1fb);
 text(x+20,y+96,"NATIVE KERNEL / READ-ONLY TEST",1,0x81d2b5);
 rect(x+18,y+118,544,32,0x0b1424);
 const char*line=s->dma==DMAR_IDENTITY?"DMA TRANSLATION INACTIVE":
  s->dma==DMAR_ACTIVE?"DMA PROTECTION ACTIVE":s->dma==DMAR_POLICY?"DMA PROTECTION REQUIRED":
  s->dma==DMAR_PARTIAL?"DMA COVERAGE NOT VERIFIED":"DMA STATE COULD NOT BE VERIFIED";
 text(x+26,y+127,line,2,0xe5effb);
 text(x+243,y+171,s->bar?"8265 FULL BAR SIZE VERIFIED":"8265 BAR SIZE NOT VERIFIED",1,0xe5effb);
 text(x+243,y+196,"NO FIRMWARE UPLOAD OR RADIO USE",1,0xc3cde0);
 text(x+243,y+221,"SEND A PHOTO OF THIS REPORT",1,0xe5effb);
 text(x+243,y+251,"DO NOT CHANGE BIOS SETTINGS",1,0xe5effb);
 text(x+243,y+301,"POWER OFF WHEN FINISHED.",1,0xe5effb);
 text(x+243,y+325,"TRIAL 10 STARTS BY DEFAULT.",1,0xc3cde0);
 char msg[DMAR_REPORT_LEN];dmar_preflight_text(s,msg);
 text(x+243,y+351,msg,1,0xc3cde0);
 struct report_qr q;
 if(report_qr_encode(&q,msg,sizeof msg-1)){
  enum { M=5,S=(REPORT_QR_SIDE+8)*M };
  const int px=x+22,py=y+164;
  rect(px,py,S,S,0xffffff);
  for(unsigned r=0;r<REPORT_QR_SIDE;r++)for(unsigned c=0;c<REPORT_QR_SIDE;c++)
   if(q.cells[r][c]&1)rect(px+(int)(c+4)*M,py+(int)(r+4)*M,M,M,0);
 }
}
#endif
#ifdef VORAMNIA_NATIVE_8265_TRIAL
static const char* native_label(const struct native_wifi_status*s){
 if(!s)return "CHECKING PCI SAFETY AND CARD CLOCK";
 switch(s->guard){
 case IWL_NATIVE_MISSING:return "INTEL 8265 NOT FOUND";
 case IWL_NATIVE_AMBIGUOUS:return "PCI INVENTORY INCOMPLETE OR AMBIGUOUS";
 case IWL_NATIVE_NO_SEED:return "FIRMWARE BAR EVIDENCE UNAVAILABLE";
 case IWL_NATIVE_ID_CHANGED:return "PCI IDENTITY CHANGED";
 case IWL_NATIVE_BAR_CHANGED:return "PCI BAR ASSIGNMENT CHANGED";
 case IWL_NATIVE_ACTIVE:return "PCI DEVICE OR INTERRUPTS STILL ACTIVE";
 case IWL_NATIVE_CAPS_UNKNOWN:return "PCI CAPABILITY CHECK DID NOT PASS";
 case IWL_NATIVE_POWERED_DOWN:return "CARD NOT IN D0 POWER STATE";
 case IWL_NATIVE_CONFIG_UNAVAILABLE:return "PCI CONFIGURATION UNAVAILABLE";
 case IWL_NATIVE_BAD_MAPPING:return "SAFE CONTROL PAGE NOT AVAILABLE";
 default:break;
 }
 switch(s->clock){
 case IWL_CLOCK_READY:return "8265 CLOCK READY";
 case IWL_CLOCK_TIMEOUT:return "NO CLOCK ACKNOWLEDGMENT";
 case IWL_CLOCK_CLEANUP:return "CLEANUP UNCERTAIN - POWER OFF";
 case IWL_CLOCK_MAC_BUSY:return "CARD MAC BUSY - CLOCK UNCHANGED";
 case IWL_CLOCK_NO_MMIO:return "CONTROL REGISTER ACCESS FAILED";
 case IWL_CLOCK_CLAIM_FAILED:return "PCI ACCESS CHECK DID NOT PASS";
 default:return "SAFE CLOCK SOURCE NOT AVAILABLE";
 }
}
void draw_native_wifi(const struct boot_info*b,const struct native_wifi_status*s){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-580)/2,y=(cy1-390)/2;
 rect(0,0,cx1,cy1,0x0c1020);
 rect(x,y,580,390,0xa593ec);
 rect(x+1,y+1,578,388,0x161d31);
 rect(x+1,y+1,578,44,0x35285a);
 text(x+20,y+15,"VORAMNIA TRIAL 12",2,0xffffff);
 text(x+20,y+67,"NATIVE WI-FI BRING-UP",2,0xc6b9ff);
 text(x+20,y+95,"UEFI BOOT SERVICES EXITED",1,0x82dcbc);
 rect(x+18,y+118,544,33,0x0b1322);
 text(x+26,y+129,native_label(s),2,s&&s->clock==IWL_CLOCK_READY?0x82dcbc:0xf5f3ff);
 if(!s){text(x+22,y+171,"IF THIS STALLS, POWER OFF TO RETURN TO TRIAL 10.",1,0xf5f3ff);return;}
 text(x+246,y+180,"SCAN OR PHOTOGRAPH THE QR",1,0xf5f3ff);
 text(x+246,y+210,"NO NETWORK CONNECTION",1,0xf5f3ff);
 text(x+246,y+232,"NO PASSWORDS OR AUTO-UPLOAD",1,0xcac8de);
 text(x+246,y+262,s->timer==WIFI_TIME_PM?"TIMER: ACPI PM":
      s->timer==WIFI_TIME_TSC?"TIMER: CPU REFERENCE":"TIMER: NOT USED",1,0xcac8de);
 text(x+246,y+304,"POWER OFF WHEN FINISHED.",1,0xf5f3ff);
 text(x+246,y+329,"TRIAL 10 STARTS BY DEFAULT.",1,0xcac8de);
 char msg[31];native_wifi_text(s,msg);
 text(x+246,y+353,msg,1,0xcac8de);
 struct report_qr q;
 if(report_qr_encode(&q,msg,sizeof msg-1)){
  enum { M=5,S=(REPORT_QR_SIDE+8)*M };
  int qx=x+22,qy=y+165;
  rect(qx,qy,S,S,0xffffff);
  for(unsigned r=0;r<REPORT_QR_SIDE;r++)for(unsigned c=0;c<REPORT_QR_SIDE;c++)
   if(q.cells[r][c]&1)rect(qx+(int)(c+4)*M,qy+(int)(r+4)*M,M,M,0);
 }
}
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
#ifdef VORAMNIA_8265_SURVEY_LAB
static void note_glyph(int,int,unsigned char);
#endif
static const char*init_detail(const struct native_init_report*s){
#ifdef VORAMNIA_8265_CONTINUE_LAB
 if(s->result==IWL_BOOT_QUARANTINED)return "SAFE SHUTDOWN NOT VERIFIED";
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(s->result==IWL_BOOT_JOIN_ACTIVE_DONE||s->result==IWL_BOOT_JOIN_ACTIVE_FAILED||
    s->result==IWL_BOOT_JOIN_ACTIVE_TIMEOUT||s->result==IWL_BOOT_JOIN_ACTIVE_REJECTED){
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  static const char*const join[]={"JOIN FAILED","JOIN MAC CONTEXT","JOIN PHY CONTEXT",
   "JOIN ADD STATION","JOIN MGMT QUEUE","JOIN AUTH TX","JOIN AUTH WAIT",
   "JOIN ASSOC TX","JOIN ASSOC WAIT","JOIN MAC ASSOC","JOIN EAPOL1 WAIT",
   "JOIN EAPOL2 TX","JOIN EAPOL3 WAIT","JOIN PTK INSTALL","JOIN GTK INSTALL",
   "JOIN EAPOL4 TX","JOIN DATA QUEUE","JOIN DHCP TX","JOIN DHCP WAIT",
   "JOIN DNS TX","JOIN DNS WAIT","JOIN ICMP TX","JOIN ICMP WAIT",
   "UPDATE DNS TX","UPDATE DNS WAIT","UPDATE TCP TX","UPDATE TCP WAIT","JOIN COMPLETE"};
#else
  static const char*const join[]={"JOIN FAILED","JOIN MAC CONTEXT","JOIN PHY CONTEXT",
   "JOIN ADD STATION","JOIN MGMT QUEUE","JOIN AUTH TX","JOIN AUTH WAIT",
   "JOIN ASSOC TX","JOIN ASSOC WAIT","JOIN MAC ASSOC","JOIN EAPOL1 WAIT",
   "JOIN EAPOL2 TX","JOIN EAPOL3 WAIT","JOIN PTK INSTALL","JOIN GTK INSTALL",
   "JOIN EAPOL4 TX","JOIN DATA QUEUE","JOIN DHCP TX","JOIN DHCP WAIT",
   "JOIN DNS TX","JOIN DNS WAIT","JOIN ICMP TX","JOIN ICMP WAIT","JOIN COMPLETE"};
#endif
  if(s->join_stage<sizeof join/sizeof join[0])return join[s->join_stage];
 }
#endif
#ifdef VORAMNIA_8265_ROUTE_DETAIL_LAB
 static const char*const route[]={"","UPSTREAM TOPOLOGY UNKNOWN","UNSUPPORTED ROOT PORT",
  "PCI CONFIG READ FAILED","BRIDGE MEMORY DECODE OFF","CARD BUS MASTER ALREADY ON",
  "PCI IDENTITY CHANGED","ROOT CAPABILITY INVALID","ROOT PORT NOT IN D0",
  "ROOT MSI ENABLED","ROOT MSI-X ENABLED","ROOT SLOT CONTROL PRESENT",
  "ROOT EVENTS ENABLED","PCIE LINK NOT READY","LEGACY INTERRUPT NOT MASKED",
  "SHARED BRIDGE BUS RANGE","ANOTHER DEVICE ON THIS BUS","ROOT POWER CAPABILITY MISSING",
  "SLOT SUPPORTS HOT PLUG","SLOT POWER OR LATCH HARDWARE",
  "SLOT CONTROLS STILL ACTIVE","SLOT STATUS NOT SAFE",
  "LEGACY INTERRUPT ALREADY PENDING","CARD INTERRUPT NOT MASKED",
  "BRIDGE INTERRUPT STATE NOT SAFE"};
 if(s->stage==IWL_LINK_ROUTE&&s->route_detail&&(unsigned)s->route_detail<sizeof route/sizeof route[0])
  return route[s->route_detail];
#endif
 static const char*const sub[]={"", "TRANSFER PLAN", "MAC ACCESS LEASE",
  "UNEXPECTED TX QUEUE", "STALE COMPLETION", "SRAM BANK CHECK","BUFFER CHECK",
  "DESCRIPTOR WRITE","MAC RELEASE","DEVICE ERROR","NO NEW TX SUMMARY","TIMER FAILED",
  "ACK LEASE","ACK CLEAR CHECK","SRAM RESTORE","ACK LEASE RELEASE",
  "CHUNK ACKNOWLEDGED","CPU SECTION MARKER"};
 if(s->stage==IWL_LINK_UPLOAD&&s->transfer&&(unsigned)s->transfer<sizeof sub/sizeof sub[0])
  return sub[s->transfer];
 static const char*const stage[]={"NO DEVICE CHANGES","PCI ACCESS","CONTROL REGISTERS",
  "FIRMWARE OWNERSHIP","LOCAL CARD RESET","CLOCK WAKE","MAC ACCESS","RADIO SWITCH BLOCKED",
  "QUEUE QUIESCENCE","LIVE DMA CHECK","BUS MASTER ARM","RX QUEUE","FIRMWARE TRANSFER","WAITING FOR ALIVE","RADIO AND MAC SETUP","FIRMWARE MAILBOX","KEEP WARM DMA PAGE","FIRMWARE CPU RELEASE","RX POINTERS / BME OFF","UPSTREAM PCIE ROUTE","FIRMWARE PROFILE","TX SCHEDULER GATE","INIT BOARD COMMANDS","INIT RADIO CALIBRATION","REGULAR FIRMWARE","PASSIVE WI-FI SURVEY"
#ifdef VORAMNIA_8265_JOIN_LAB
  ,  "LOCAL CREDENTIAL INPUT","SURVEY NETWORK MATCH","WPA2 JOIN HARDWARE GAP"
#endif
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
  ,"ACTIVE STATION JOIN"
#endif
 };
 return (unsigned)s->stage<sizeof stage/sizeof stage[0]?stage[s->stage]:"UNKNOWN STAGE";
}
#ifdef VORAMNIA_8265_CONTINUE_LAB
const char* native_init_screen_detail(const struct native_init_report*s){return init_detail(s);}
#endif
static const char*init_label(const struct native_init_report*s){
 if(!s)return "8265 STARTUP TEST RUNNING";
#ifdef VORAMNIA_8265_JOIN_LAB
 if(s->result==IWL_BOOT_CREDENTIALS_CANCELED)return "LOCAL CREDENTIAL ENTRY CANCELED";
 if(s->result==IWL_BOOT_CREDENTIALS_UNAVAILABLE)return "LOCAL CREDENTIAL ENTRY UNAVAILABLE";
#endif
 if(s->pci!=IWL_NATIVE_WINDOW_READY)return s->pci==IWL_NATIVE_MISSING?
  "INTEL 8265 NOT DETECTED":"SAFE PCI ACCESS NOT AVAILABLE";
 if(!s->ran)return s->timer?"STARTUP NOT ATTEMPTED":
  s->dma==DMAR_IDENTITY?"SAFE TIMER UNAVAILABLE":"SAFE DMA PATH UNAVAILABLE";
 switch(s->result){
 case IWL_BOOT_ALIVE:return "8265 FIRMWARE REPLIED";
#ifdef VORAMNIA_8265_COMMAND_LAB
 case IWL_BOOT_BOARD_READY:return "8265 BOARD SETTINGS VERIFIED";
 case IWL_BOOT_COMMAND_FAILED:return "8265 COMMAND QUEUE STOPPED";
 case IWL_BOOT_COMMAND_TIMEOUT:return "8265 BOARD READ TIMED OUT";
 case IWL_BOOT_BAD_BOARD:return "8265 BOARD DATA NOT USABLE";
#ifdef VORAMNIA_8265_CAL_LAB
 case IWL_BOOT_CALIBRATED:return "8265 INIT CALIBRATION VERIFIED";
 case IWL_BOOT_CAL_FAILED:return "8265 CALIBRATION STOPPED";
 case IWL_BOOT_CAL_TIMEOUT:return "8265 CALIBRATION TIMED OUT";
#ifdef VORAMNIA_8265_RUNTIME_LAB
 case IWL_BOOT_RT_REPLAYED:return "8265 REGULAR FIRMWARE VERIFIED";
 case IWL_BOOT_RT_TIMEOUT:return "8265 REGULAR COMMAND TIMED OUT";
 case IWL_BOOT_RT_NO_ALIVE:return "8265 REGULAR FIRMWARE NO REPLY";
 case IWL_BOOT_RT_FAILED:return "8265 REGULAR FIRMWARE STOPPED";
#ifdef VORAMNIA_8265_SURVEY_LAB
 case IWL_BOOT_SURVEY_READY:return "PASSIVE SCAN COMPLETE";
 case IWL_BOOT_SURVEY_FAILED:return "WI-FI SCAN NOT ACCEPTED";
 case IWL_BOOT_SURVEY_TIMEOUT:return "WI-FI SCAN TIMED OUT";
#ifdef VORAMNIA_8265_JOIN_LAB
 case IWL_BOOT_JOIN_NO_NETWORK:return "REQUESTED NETWORK NOT FOUND";
 case IWL_BOOT_JOIN_NOT_WPA2:return "NETWORK NOT WPA2-PSK CCMP";
 case IWL_BOOT_JOIN_GAP:return "WPA2 MATCHED - TX PATH UNVERIFIED";
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 case IWL_BOOT_JOIN_ACTIVE_DONE:
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  if(s->update_status==WU_STAGED)return "WPA2 JOIN + SIGNED UPDATE STAGED";
  if(s->update_status==WU_FETCHING)return "WPA2 JOIN + UPDATE FETCHING";
  if(s->update_status)return "WPA2 JOIN + UPDATE NOT STAGED";
#endif
  return "WPA2 JOIN COMPLETE";
 case IWL_BOOT_JOIN_ACTIVE_FAILED:return "WPA2 JOIN STOPPED";
 case IWL_BOOT_JOIN_ACTIVE_TIMEOUT:return "WPA2 JOIN TIMED OUT";
 case IWL_BOOT_JOIN_ACTIVE_REJECTED:return "WPA2 JOIN REJECTED";
#endif
#endif
#endif
#endif
#endif
#endif
 case IWL_BOOT_QUARANTINED:return "SHUTDOWN UNCERTAIN";
 case IWL_BOOT_REJECTED:return "FIRMWARE FILE DID NOT VERIFY";
 case IWL_BOOT_NO_DMA:return "DMA BUFFERS COULD NOT BE RESERVED";
 case IWL_BOOT_START_FAILED:return "STARTUP STOPPED AT SAFETY CHECK";
 case IWL_BOOT_TRANSFER_FAILED:return "FIRMWARE TRANSFER DID NOT COMPLETE";
 case IWL_BOOT_ALIVE_TIMEOUT:return "TRANSFER DONE - NO FIRMWARE REPLY";
 case IWL_BOOT_FIRMWARE_ERROR:return "FIRMWARE REPORTED AN ERROR";
 case IWL_BOOT_RX_RADIO_BLOCKED:return "FIRMWARE REPLY - RADIO BLOCKED";
 case IWL_BOOT_BAD_RX:return "FIRMWARE REPLY COULD NOT BE READ";
 default:return "STARTUP DID NOT RUN";
 }
}
#ifdef VORAMNIA_8265_CONTINUE_LAB
const char* native_init_screen_label(const struct native_init_report*s){return init_label(s);}
#endif
void draw_native_init(const struct boot_info*b,const struct native_init_report*s){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-680)/2,y=(cy1-414)/2;
 rect(0,0,cx1,cy1,0x0a1422);rect(x,y,680,414,0x64a4bf);
 rect(x+1,y+1,678,412,0x142239);rect(x+1,y+1,678,44,0x19506a);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 text(x+22,y+15,"VORAMNIA WIFI LAB 43",2,0xffffff);
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 42",2,0xffffff);
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 41",2,0xffffff);
#elif defined(VORAMNIA_8265_JOIN_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 40",2,0xffffff);
#elif defined(VORAMNIA_8265_CONTINUE_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 39",2,0xffffff);
#elif defined(VORAMNIA_8265_BRIDGE_IRQ_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 38",2,0xffffff);
#elif defined(VORAMNIA_8265_FIXED_SLOT_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 36",2,0xffffff);
#elif defined(VORAMNIA_8265_ROUTE_DETAIL_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 35",2,0xffffff);
#elif defined(VORAMNIA_8265_SURVEY_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 34",2,0xffffff);
#elif defined(VORAMNIA_8265_RUNTIME_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 33",2,0xffffff);
#elif defined(VORAMNIA_8265_CAL_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 32",2,0xffffff);
#elif defined(VORAMNIA_8265_COMMAND_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 31",2,0xffffff);
#else
 text(x+22,y+15,"VORAMNIA WIFI LAB 22",2,0xffffff);
#endif
 text(x+20,y+68,"INTEL 8265 FIRMWARE STARTUP",2,0xa9daed);
 text(x+20,y+100,"NATIVE KERNEL / ONE-BOOT DIAGNOSTIC",1,0x8ecdc2);
 rect(x+18,y+124,584,34,0x0a1627);
 text(x+26,y+135,init_label(s),2,s&&s->ran&&s->result==IWL_BOOT_ALIVE?0x89e0bf:0xeef6fa);
 if(!s){text(x+22,y+185,"IF THIS STALLS, POWER OFF. TRIAL 10 STILL STARTS BY DEFAULT.",1,0xeef6fa);return;}
#ifdef VORAMNIA_8265_JOIN_LAB
#ifdef VORAMNIA_8265_ACTIVE_JOIN_LAB
 if(s->result==IWL_BOOT_JOIN_ACTIVE_DONE||s->result==IWL_BOOT_JOIN_ACTIVE_FAILED||
    s->result==IWL_BOOT_JOIN_ACTIVE_TIMEOUT||s->result==IWL_BOOT_JOIN_ACTIVE_REJECTED){
  text(x+252,y+182,s->result==IWL_BOOT_JOIN_ACTIVE_DONE?"ACTIVE STATION JOIN COMPLETE":
       "ACTIVE STATION JOIN STOPPED",1,s->result==IWL_BOOT_JOIN_ACTIVE_DONE?0x89e0bf:0xffcb99);
  text(x+252,y+203,"EXACT STAGE:",1,0x8ecdc2);
  text(x+252,y+221,init_detail(s),1,0xeef6fa);
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
  if(s->update_status){
   const int staged=s->update_status==WU_STAGED&&!native_init_quarantined(s);
   text(x+252,y+243,"NETWORK UPDATE:",1,0x8ecdc2);
   text(x+252,y+263,native_init_update_detail(s),1,
        staged?0x89e0bf:0xffcb99);
   text(x+252,y+285,"NO CREDENTIALS SHOWN OR LOGGED",1,0xeef6fa);
   text(x+252,y+307,native_init_update_note(s),1,staged?0x89e0bf:0xbdccdb);
   text(x+252,y+329,"TRIAL 10 REMAINS THE DEFAULT",1,0xbdccdb);
  }else{
   text(x+252,y+243,"NO CREDENTIALS SHOWN OR LOGGED",1,0xeef6fa);
   text(x+252,y+263,"NO DISK WRITES / NO AUTO-UPLOAD",1,0x8ecdc2);
   text(x+252,y+285,"POWER OFF WHEN FINISHED",1,0xeef6fa);
   text(x+252,y+307,"TRIAL 10 REMAINS THE DEFAULT",1,0xbdccdb);
  }
#else
  text(x+252,y+243,"NO CREDENTIALS SHOWN OR LOGGED",1,0xeef6fa);
  text(x+252,y+263,"NO DISK WRITES / NO AUTO-UPLOAD",1,0x8ecdc2);
  text(x+252,y+285,"POWER OFF WHEN FINISHED",1,0xeef6fa);
  text(x+252,y+307,"TRIAL 10 REMAINS THE DEFAULT",1,0xbdccdb);
#endif
 }else
#endif
 if(s->result==IWL_BOOT_JOIN_GAP||s->result==IWL_BOOT_JOIN_NO_NETWORK||
    s->result==IWL_BOOT_JOIN_NOT_WPA2||s->result==IWL_BOOT_CREDENTIALS_CANCELED||
    s->result==IWL_BOOT_CREDENTIALS_UNAVAILABLE){
  if(s->result==IWL_BOOT_JOIN_GAP){
   text(x+252,y+182,"WPA2 PSK NETWORK MATCHED",1,0x8ecdc2);
   text(x+252,y+203,"CHANNEL:",1,0x8ecdc2);number(x+306,y+198,s->join_channel,0xeef6fa);
   text(x+252,y+228,"STOPPED BEFORE ASSOCIATION OR TX",1,0xffcb99);
   text(x+252,y+249,"FIRMWARE ACTIVE STATION UNVERIFIED",1,0xffcb99);
   text(x+252,y+271,"NO NETWORK CONNECTION CLAIMED",1,0xeef6fa);
   text(x+252,y+293,"NO CREDENTIALS SHOWN OR LOGGED",1,0xeef6fa);
  }else if(s->result==IWL_BOOT_JOIN_NO_NETWORK){
   text(x+252,y+182,"REQUESTED NETWORK NOT IN SURVEY",1,0xeef6fa);
   text(x+252,y+207,"NO CREDENTIALS SHOWN OR LOGGED",1,0x8ecdc2);
   text(x+252,y+231,"NOT CONNECTED. TRIAL 10 REMAINS DEFAULT.",1,0xbdccdb);
  }else if(s->result==IWL_BOOT_JOIN_NOT_WPA2){
   text(x+252,y+182,"NETWORK IS NOT WPA2-PSK CCMP",1,0xeef6fa);
   text(x+252,y+207,"NO CREDENTIALS SHOWN OR LOGGED",1,0x8ecdc2);
   text(x+252,y+231,"NOT CONNECTED. TRIAL 10 REMAINS DEFAULT.",1,0xbdccdb);
  }else{
   text(x+252,y+182,"LOCAL ENTRY DID NOT COMPLETE",1,0xeef6fa);
   text(x+252,y+207,"NO NETWORK CONNECTION CLAIMED",1,0x8ecdc2);
   text(x+252,y+231,"NO CREDENTIALS SHOWN OR LOGGED",1,0xbdccdb);
  }
 }else
#endif
#ifdef VORAMNIA_8265_SURVEY_LAB
 if(s->result==IWL_BOOT_SURVEY_READY){
  text(x+252,y+182,"NEARBY WI-FI / LISTEN ONLY",1,0x8ecdc2);
  if(!s->networks.count)text(x+252,y+211,"NO NAMED NETWORKS FOUND.",1,0xeef6fa);
  for(unsigned i=0;i<s->networks.count&&i<IWL_SURVEY_LIMIT;i++)
   for(unsigned j=0;j<32&&s->networks.name[i][j];j++)
    note_glyph(x+252+(int)j*12,y+208+(int)i*17,(unsigned char)s->networks.name[i][j]);
  text(x+252,y+353,"NOT CONNECTED. TRIAL 10 REMAINS THE DEFAULT.",1,0xbdccdb);
 }else
#endif
 {
 text(x+252,y+182,"LAST STAGE:",1,0x8ecdc2);
 text(x+252,y+200,init_detail(s),1,0xeef6fa);
 if(s->faults&1)text(x+252,y+211,"DMA HARDWARE FAULT",1,0xffcb99);
 else if(s->faults&2)text(x+252,y+211,"FIRMWARE EXECUTION FAULT",1,0xffcb99);
 text(x+252,y+226,"FIRMWARE CHUNKS ACKNOWLEDGED:",1,0x8ecdc2);
 number(x+252,y+242,s->chunks,0xeef6fa);
 text(x+252,y+271,"NO NETWORK CONNECTION OR PASSWORDS",1,0xeef6fa);
 text(x+252,y+295,"SEND A PHOTO OF THIS REPORT",1,0xeef6fa);
 text(x+252,y+321,s->result==IWL_BOOT_QUARANTINED?"POWER OFF REQUIRED":"POWER OFF WHEN FINISHED",1,0xeef6fa);
 text(x+252,y+343,s->emergency==1?"PCI BUS MASTER OFF / MEMORY HELD":"TRIAL 10 STARTS BY DEFAULT",1,0xbdccdb);
 }
 char msg[INIT_REPORT_LEN],first[61];native_init_text(s,msg);
 for(unsigned i=0;i<60;i++)first[i]=msg[i];
 first[60]=0;
 text(x+252,y+367,first,1,0xbdccdb);
 text(x+252,y+381,msg+61,1,0xbdccdb);
 struct report_qr q;
 if(report_qr_encode(&q,msg,sizeof msg-1)){
  enum { M=5,S=(REPORT_QR_SIDE+8)*M };
  const int px=x+22,py=y+176;
  rect(px,py,S,S,0xffffff);
  for(unsigned r=0;r<REPORT_QR_SIDE;r++)for(unsigned c=0;c<REPORT_QR_SIDE;c++)
   if(q.cells[r][c]&1)rect(px+(int)(c+4)*M,py+(int)(r+4)*M,M,M,0);
 }
}
#ifdef VORAMNIA_8265_JOIN_LAB
void draw_wifi_credentials_prompt(const struct boot_info*b,const struct wifi_credentials*c){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-680)/2,y=(cy1-414)/2;
 rect(0,0,cx1,cy1,0x0a1422);
 rect(x,y,680,414,0x64a4bf);
 rect(x+1,y+1,678,412,0x142239);
 rect(x+1,y+1,678,44,0x19506a);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 text(x+22,y+15,"VORAMNIA WIFI LAB 43",2,0xffffff);
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 42",2,0xffffff);
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
 text(x+22,y+15,"VORAMNIA WIFI LAB 41",2,0xffffff);
#else
 text(x+22,y+15,"VORAMNIA WIFI LAB 40",2,0xffffff);
#endif
 text(x+22,y+68,"LOCAL WI-FI CREDENTIAL ENTRY",2,0xa9daed);
 text(x+22,y+99,"PRIVATE RAM ONLY / NOT LOGGED OR SAVED",1,0x8ecdc2);
 text(x+22,y+139,"NETWORK NAME (MASKED):",2,0xeef6fa);
 rect(x+22,y+163,636,30,0x0a1627);
 if(c){
  const unsigned sn=c->ssid_len<32?c->ssid_len:32;
  for(unsigned i=0;i<sn;i++)rect(x+28+(int)i*13,y+171,9,14,0xa9daed);
  if(c->field==WIFI_CRED_FIELD_SSID)rect(x+28+(int)sn*13,y+171,9,14,0x89e0bf);
  text(x+22,y+223,"WPA2 PASSWORD (MASKED):",2,0xeef6fa);
  rect(x+22,y+247,636,30,0x0a1627);
  const unsigned pn=c->pass_len<63?c->pass_len:63;
  for(unsigned i=0;i<pn;i++)rect(x+28+(int)i*10,y+255,6,14,0xe9c46a);
  if(c->field==WIFI_CRED_FIELD_PASS||c->field==WIFI_CRED_FIELD_READY)
   rect(x+28+(int)pn*10,y+255,6,14,0x89e0bf);
  if(c->error)text(x+22,y+292,"ENTRY NOT READY - CHECK LENGTH",2,0xffcb99);
  else text(x+22,y+292,c->field==WIFI_CRED_FIELD_SSID?"ENTER NETWORK NAME":"ENTER WPA2 PASSWORD",1,0xbdccdb);
 }
 text(x+22,y+332,"TYPE / BACKSPACE / ENTER NEXT OR CONFIRM",1,0xbdccdb);
 text(x+22,y+350,"ESC CANCELS WITHOUT STARTING THE CARD",1,0xbdccdb);
 text(x+22,y+374,"NO CREDENTIAL IS SHOWN, LOGGED, QR-CODED OR SAVED",1,0x8ecdc2);
 text(x+22,y+392,"NOTHING IS SENT UNTIL A LATER QUALIFIED LAB",1,0x8ecdc2);
}
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
void draw_update_action_prompt(const struct boot_info*b){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-680)/2,y=(cy1-414)/2;
 rect(0,0,cx1,cy1,0x0a1422);
 rect(x,y,680,414,0x64a4bf);
 rect(x+1,y+1,678,412,0x142239);
 rect(x+1,y+1,678,44,0x19506a);
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 text(x+22,y+15,"VORAMNIA WIFI LAB 43",2,0xffffff);
#else
 text(x+22,y+15,"VORAMNIA WIFI LAB 42",2,0xffffff);
#endif
 text(x+22,y+68,"MANUAL NETWORK UPDATE",2,0xa9daed);
 text(x+22,y+100,"OWNER ACTION ONLY / NO AUTO-CHECK OR AUTO-INSTALL",1,0x8ecdc2);
 text(x+22,y+150,"F: FETCH AND VERIFY SIGNED UPDATE AFTER JOIN",2,0xeef6fa);
 text(x+22,y+190,"ENTER: JOIN WI-FI ONLY",2,0xeef6fa);
 text(x+22,y+250,"THE FETCH USES THE COMPILED OWNER URL",1,0xbdccdb);
 text(x+22,y+270,"NO URL, CREDENTIAL OR NETWORK NAME IS LOGGED",1,0xbdccdb);
 text(x+22,y+310,"SIGNED PACKAGE IS VERIFIED BY THE EXISTING STAGER",1,0x8ecdc2);
 text(x+22,y+330,"STAGING IS IN RAM AFTER EXIT BOOT SERVICES",1,0x8ecdc2);
 text(x+22,y+370,"ESC: JOIN ONLY",1,0xbdccdb);
}
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
void draw_persist_update_prompt(const struct boot_info*b){
 fb=b;cx0=cy0=0;cx1=(int)b->width;cy1=(int)b->height;
 const int x=(cx1-680)/2,y=(cy1-414)/2;
 rect(0,0,cx1,cy1,0x0a1422);
 rect(x,y,680,414,0x64a4bf);
 rect(x+1,y+1,678,412,0x142239);
 rect(x+1,y+1,678,44,0x19506a);
 text(x+22,y+15,"VORAMNIA WIFI LAB 43",2,0xffffff);
 text(x+22,y+68,"MANUAL NETWORK UPDATE",2,0xa9daed);
 text(x+22,y+100,"OWNER ACTION ONLY / NO AUTO-CHECK OR AUTO-INSTALL",1,0x8ecdc2);
 text(x+22,y+150,"F: FETCH AND VERIFY SIGNED UPDATE OVER WI-FI",2,0xeef6fa);
 text(x+22,y+190,"ESC OR ENTER: CANCEL WITHOUT NETWORK",2,0xeef6fa);
 text(x+22,y+250,"THE FETCH USES THE COMPILED OWNER URL",1,0xbdccdb);
 text(x+22,y+270,"NO URL, CREDENTIAL OR NETWORK NAME IS LOGGED",1,0xbdccdb);
 text(x+22,y+310,"SIGNED PACKAGE IS VERIFIED AND STAGED ON THIS USB",1,0x8ecdc2);
 text(x+22,y+330,"ACTIVE BOOT FILE AND FACTORY TRIAL 10 STAY INTACT",1,0x8ecdc2);
 text(x+22,y+370,"YOU MUST PRESS A, THEN Y, TO APPLY",1,0xbdccdb);
}
#endif
#endif
#endif
#endif
static const char*names[ICON_COUNT]={"NAROTH","AETHER","NEXIO","PARALLAX","SCALE"};
static const uint32_t colors[ICON_COUNT]={0xa78bfa,0x57c5e8,0x70e0b1,0xf1ad69,0xded8f5};
static void icon_draw(const struct desktop*d,int i){int x=d->icons[i].x,y=d->icons[i].y,sel=i==d->selected;uint32_t c=colors[i];rect(x,y,ICON_W,ICON_H,sel?0x272345:0x151b2e);rect(x,y,ICON_W,2,sel?c:0x394059);rect(x+35,y+10,42,42,0x0e1323);rect(x+39,y+14,34,34,c);rect(x+44,y+19,24,24,0x151b2e);
 rect(x+43,y+18,26,26,0x151b2e);char letter[2]={names[i][0],0};text(x+50,y+23,letter,2,c);text(x+8,y+62,names[i],2,0xe5e8f6);}
/* Deterministic, clipped procedural wallpaper; no assets or animation required. */
static uint32_t star_hash(uint32_t n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
static void wallpaper(int w,int h){
 for(int y=cy0;y<cy1;y++){unsigned t=(unsigned)y*12/(unsigned)h;rect(0,y,w,1,((3+t/3)<<16)|((5+t/3)<<8)|(12+t));}
 for(unsigned i=0;i<840;i++){
  uint32_t a=star_hash(i+31),b=star_hash(i+1901);
  int x=(int)(a%(unsigned)w),y=(int)(b%(unsigned)h);
  if(i<520){int spread=h/3;int offset=(int)(b%(unsigned)spread)-spread/2;y=h/3+x*h/(3*w)+offset;rect(x,y,1,1,(i%5==0)?0x34314e:0x181d36);}
  else {uint32_t c=i%17==0?0xa4b5d6:i%4==0?0x52658b:0x303b58;rect(x,y,1,1,c);if(i%53==0){rect(x-1,y,3,1,0x52658b);rect(x,y-1,1,3,0x52658b);rect(x,y,1,1,0xc0cbe0);}}
 }
}
static void settings_draw(const struct desktop*d){
 int x=(d->w-SETTINGS_W)/2,y=(d->h-SETTINGS_H)/2;
 rect(x,y,SETTINGS_W,SETTINGS_H,0x111827);rect(x,y,SETTINGS_W,1,0x52658b);
 rect(x,y,SETTINGS_W,32,0x1b2438);text(x+12,y+9,"SETTINGS",2,0xe5e8f6);
 rect(x+SETTINGS_W-32,y,32,32,0x303b58);text(x+SETTINGS_W-21,y+9,"X",2,0xffffff);
 const char* tabs[SETTINGS_PAGE_COUNT]={"UPDATES","DESKTOP","APPLICATIONS","HARDWARE"};
 for(unsigned i=0;i<SETTINGS_PAGE_COUNT;i++){
  int tx=x+SETTINGS_TAB_X+(int)i*SETTINGS_TAB_W;
  rect(tx,y+SETTINGS_TAB_Y,SETTINGS_TAB_W-4,SETTINGS_TAB_H,i==d->settings_page?0x394765:0x1b2438);
  text(tx+8,y+SETTINGS_TAB_Y+8,tabs[i],1,0xe5e8f6);
 }
 if(d->settings_page==SETTINGS_DESKTOP){
  text(x+20,y+80,"DESKTOP CONTROL",2,0xe5e8f6);
  text(x+20,y+108,"EXACT PIXEL PLACEMENT / NO FORCED GRID",1,0xbfc4d9);
  rect(x+20,y+SETTINGS_STEP_Y,SETTINGS_STEP_W,28,0x303b58);
  text(x+28,y+SETTINGS_STEP_Y+7,d->step==1?"MOVE STEP: 1 PIXEL":"MOVE STEP: 16 PIXELS",2,0xe5e8f6);
  text(x+20,y+180,"SPACE OR CLICK TO CHANGE KEYBOARD MOVE STEP",1,0xbfc4d9);
  text(x+20,y+198,"F2 SAVES LAYOUT AND STEP IF STORAGE IS READY",1,0xbfc4d9);
  text(x+20,y+216,"WALLPAPER: OMNIVARETH DEEP SPACE",1,0xbfc4d9);
 }else if(d->settings_page==SETTINGS_APPS){
  text(x+20,y+80,"APPLICATION COMPATIBILITY",2,0xe5e8f6);
  text(x+20,y+116,"LINUX ELF64: STATIC LOAD PLAN PREFLIGHT",1,0xbfc4d9);
  text(x+20,y+138,"WINDOWS PE64: STATIC LOAD PLAN PREFLIGHT",1,0xbfc4d9);
  text(x+20,y+158,"ANDROID APK / IOS IPA: PACKAGE MARKERS ONLY",1,0xbfc4d9);
  text(x+20,y+178,"XAPK / SPLIT PACKAGES: NOT IMPLEMENTED",1,0xbfc4d9);
  text(x+20,y+200,"EXTERNAL APPLICATION EXECUTION: NOT AVAILABLE",1,0xe5e8f6);
  text(x+20,y+220,"NO FILE BROWSER OR IMPORT SERVICE IN THIS BUILD",1,0xbfc4d9);
 }else if(d->settings_page==SETTINGS_HARDWARE){
  const struct hardware_report*r=&d->hardware;
  text(x+20,y+78,"HARDWARE DIAGNOSTICS",2,0xe5e8f6);
  if(!r->valid){text(x+20,y+108,"HARDWARE REPORT NOT COLLECTED",1,0xbfc4d9);}
  else{
   text(x+20,y+104,"FRAMEBUFFER",1,0xbfc4d9);number(x+120,y+100,(unsigned)d->w,0xe5e8f6);text(x+190,y+104,"X",1,0xbfc4d9);number(x+208,y+100,(unsigned)d->h,0xe5e8f6);
   text(x+20,y+124,"ALLOCATABLE FREE MIB",1,0xbfc4d9);number(x+170,y+120,r->ram_mib,0xe5e8f6);
   text(x+20,y+144,"PCI ENUMERATED",1,0xbfc4d9);number(x+140,y+140,r->pci_count,0xe5e8f6);text(x+200,y+144,"OF",1,0xbfc4d9);number(x+225,y+140,r->pci_total,0xe5e8f6);
   text(x+20,y+164,"NVME",1,0xbfc4d9);number(x+70,y+160,r->nvme,0xe5e8f6);
   text(x+150,y+164,"SATA",1,0xbfc4d9);number(x+200,y+160,r->sata,0xe5e8f6);
   text(x+280,y+164,"USB",1,0xbfc4d9);number(x+330,y+160,r->usb,0xe5e8f6);
   text(x+20,y+184,"NETWORK",1,0xbfc4d9);number(x+80,y+180,r->network,0xe5e8f6);
   text(x+150,y+184,"DISPLAY",1,0xbfc4d9);number(x+210,y+180,r->display,0xe5e8f6);
   text(x+20,y+204,r->paging?"OWN PAGING: YES":"OWN PAGING: NO",1,0xbfc4d9);
   text(x+235,y+204,r->acpi?"ACPI ROOT: YES":"ACPI ROOT: NO",1,0xbfc4d9);
   text(x+20,y+218,r->ps2_advertised?"8042 FIRMWARE: YES":"8042 FIRMWARE: NO",1,0xbfc4d9);
   text(x+235,y+218,r->mouse_ready?"PS2 MOUSE: READY":"PS2 MOUSE: UNAVAILABLE",1,0xbfc4d9);
   text(x+20,y+232,r->layout_storage?"VM LAYOUT STORAGE: READY":"WRITABLE STORAGE: UNAVAILABLE",1,0xbfc4d9);
   text(x+20,y+246,"DEVICE COUNTS DO NOT INDICATE DRIVER SUPPORT",1,0x80d9c0);
  }
 }else{
  text(x+20,y+80,"UPDATE POLICY",2,0xbfc4d9);
  text(x+20,y+100,"MANUAL ONLY",2,0x80d9c0);
#ifdef VORAMNIA_USB_TRIAL
#ifdef VORAMNIA_SIGNED_USB_UPDATE
  text(x+20,y+128,"INSTALLED BUILD: SIGNED USB UPDATE 1",1,0xe5e8f6);
  text(x+20,y+148,"LOCAL OWNER ACTION: BOOT MENU U",1,0xbfc4d9);
  text(x+20,y+167,"VORAUSB1 SIGNED PACKAGES ONLY",1,0xbfc4d9);
  text(x+20,y+186,"STAGED COPY KEEPS ACTIVE AND FACTORY",1,0xbfc4d9);
  text(x+20,y+205,"NO AUTO DOWNLOAD OR AUTO INSTALL",1,0xbfc4d9);
#else
  text(x+20,y+128,"INSTALLED BUILD: THINKPAD USB TRIAL " TRIAL_TAG,1,0xe5e8f6);
  text(x+20,y+148,"THIS TRIAL DOES NOT WRITE TO DISKS",1,0xbfc4d9);
  text(x+20,y+167,"APPLY SIGNED USB PACKAGES FROM POP OS",1,0xbfc4d9);
  text(x+20,y+186,"NO NETWORK OR IN-OS INSTALLER",1,0xbfc4d9);
  text(x+20,y+205,"FACTORY ROLLBACK IS AVAILABLE IN THE HOST TOOL",1,0xbfc4d9);
#endif
#else
#ifdef VORAMNIA_VM_STORAGE
  text(x+20,y+128,"INSTALLED BUILD: OWNER PREVIEW 15 VM",1,0xe5e8f6);
#else
  text(x+20,y+128,"HARDWARE PREVIEW 15: STORAGE DISABLED",1,0xe5e8f6);
#endif
  text(x+20,y+144,"AUTOMATIC CHECKS / DOWNLOADS / INSTALLS: OFF",1,0xbfc4d9);
  text(x+20,y+160,"OFFLINE VM PACKAGE CHECK / NO NETWORK SERVICE",1,0xbfc4d9);
  text(x+20,y+176,"DOWNLOAD / INSTALL / ROLLBACK: NOT AVAILABLE",1,0xbfc4d9);
  if(d->update_check_result!=UPDATE_IDLE&&d->offline.status>=OFFLINE_WRONG_ARCH){
   char label[48]="CANDIDATE: ";unsigned pos=11;
   uint32_t parts[3]={d->offline.version.major,d->offline.version.minor,d->offline.version.patch};
   for(unsigned j=0;j<3;j++){
    char digits[10];unsigned n=0;uint32_t v=parts[j];
    do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);
    while(n)label[pos++]=digits[--n];
    if(j<2)label[pos++]='.';
   }
   label[pos]=0;text(x+20,y+188,label,1,0xbfc4d9);
  }
  rect(x+20,y+SETTINGS_CHECK_Y,SETTINGS_CHECK_W,SETTINGS_CHECK_H,0x303b58);
  text(x+28,y+SETTINGS_CHECK_Y+7,"CHECK UPDATES",2,0xe5e8f6);
    const char*result="F4 CHECK";
  if(d->update_check_result!=UPDATE_IDLE){
   switch(d->offline.status){
   case OFFLINE_IO_ERROR:result="PACKAGE READ ERROR";break;
   case OFFLINE_INVALID:result="INVALID PACKAGE METADATA";break;
   case OFFLINE_WRONG_ARCH:result="INCOMPATIBLE ARCHITECTURE";break;
   case OFFLINE_NOT_NEWER:result="PACKAGE NOT NEWER THAN 0.0.15";break;
   case OFFLINE_BAD_DIGEST:result="PACKAGE DIGEST MISMATCH";break;
   case OFFLINE_UNAUTHENTICATED:result="DIGEST MATCH / UNSIGNED - INSTALL BLOCKED";break;
   default:result="NO LOCAL PACKAGE / NETWORK UNAVAILABLE";break;
   }
  }
  text(x+20,y+238,result,1,0xbfc4d9);
#endif
 }
 text(x+20,y+260,"TAB SWITCH PAGE / ESC CLOSE",1,0xbfc4d9);
}
static void note_glyph(int x,int y,unsigned char c){
 const uint8_t*glyph;
 if(c>='A'&&c<='Z')glyph=letters[c-'A'];
 else if(c>='0'&&c<='9')glyph=letters[c-'0'+26];
 else if(c>='a'&&c<='z')glyph=notes_lower[c-'a'];
 else glyph=notes_symbol[(c>=32&&c<=126?c:'?')-32];
 for(unsigned row=0;row<7;row++)for(unsigned col=0;col<5;col++)
  if(glyph[row]&(16u>>col))rect(x+(int)col*2,y+(int)row*2,2,2,0xe5e8f6);
}
static void notes_draw(const struct desktop*d){
 int x=(d->w-NOTES_W)/2,y=(d->h-NOTES_H)/2;
 rect(x,y,NOTES_W,NOTES_H,0x111827);rect(x,y,NOTES_W,32,0x1b2438);text(x+12,y+9,"OWNER NOTES",2,0xe5e8f6);
 text(x+12,y+42,d->notes_storage?"F2 SAVE / F5 OR ESC CLOSE / 240 CHARACTERS":"SESSION ONLY - NOTES DO NOT SURVIVE REBOOT",1,0xbfc4d9);
 rect(x+12,y+60,456,196,0x0b101c);
 unsigned row=0,col=0;
 for(unsigned i=0;i<d->note.length;i++){if(d->note.text[i]=='\n'){row++;col=0;}else if(++col==36){row++;col=0;}}
 unsigned first=row>=11?row-10:0;row=col=0;
 for(unsigned i=0;i<d->note.length;i++){
  char c=d->note.text[i];if(c=='\n'){row++;col=0;continue;}
  if(row>=first)note_glyph(x+20+(int)col*12,y+69+(int)(row-first)*16,(unsigned char)c);
  if(++col==36){row++;col=0;}
 }
 rect(x+20+(int)col*12,y+69+(int)(row-first)*16,2,14,0x80d9c0);
 const char*status=d->notes_status==NOTE_SAVED?"SAVED":d->notes_status==NOTE_DIRTY?"UNSAVED":d->notes_status==NOTE_SAVE_FAILED?"SAVE FAILED":!d->notes_storage?"VOLATILE - NO STORAGE":"EMPTY";
 text(x+12,y+272,status,2,0xbfc4d9);
}
#ifdef VORAMNIA_USB_TRIAL
#ifdef VORAMNIA_SIGNED_USB_UPDATE
#define WORKSPACE_TITLE "VORAMNIA USB UPDATE 1"
#else
#define WORKSPACE_TITLE "VORAMNIA USB TRIAL " TRIAL_TAG
#endif
static unsigned trial_status;
static struct report_qr trial_qr;
static unsigned trial_qr_ready;
enum { REPORT_W=422, REPORT_H=350, REPORT_SCALE=5, REPORT_BOX=(REPORT_QR_SIDE+8)*REPORT_SCALE };
static int report_x(const struct desktop*d){return (d->w-REPORT_W+140)/2;}
static int report_y(const struct desktop*d){return (d->h-REPORT_H)/2;}
static void report_update(const struct desktop*d){
 char report[]="VORA" TRIAL_TAG " RSDP=0 FADT=0 PS2=0 EFIKEY=0 EFIPTR=0 KEY=0 MOUSE=0 USB=0 NET=0";
 unsigned fields[]={fb->acpi.rsdp_valid,fb->acpi.fadt_valid,!!(trial_status&TRIAL_8042),
  fb->firmware_keyboard,fb->firmware_pointer,!!(trial_status&TRIAL_KEY),!!(trial_status&TRIAL_MOUSE),
  !!d->hardware.usb,!!d->hardware.network};
 unsigned j=0;
 for(unsigned i=0;i+1<sizeof(report);i++)if(report[i]=='='&&j<sizeof(fields)/sizeof(fields[0])){
  report[i+1]=(char)('0'+fields[j]);j++;
 }
 trial_qr_ready=report_qr_encode(&trial_qr,report,sizeof(report)-1);
}
static void report_draw(const struct desktop*d){
 int x=report_x(d),y=report_y(d);
 if(!trial_qr_ready||d->settings_open||d->notes_open||
    x>=cx1||y>=cy1||x+REPORT_W<=cx0||y+REPORT_H<=cy0)return;
 rect(x,y,REPORT_W,REPORT_H,0x12182a);
 rect(x,y,REPORT_W,2,0x6476b7);
 text(x+18,y+16,"TRIAL " TRIAL_TAG " BOOT REPORT",2,0xe8e5ff);
 text(x+18,y+43,"SCAN THE QR OR SEND A PHOTO OF THIS PANEL",1,0xbfc4d9);
 int qx=x+18,qy=y+66;
 rect(qx,qy,REPORT_BOX,REPORT_BOX,0xffffff);
 for(int r=0;r<REPORT_QR_SIDE;r++)for(int c=0;c<REPORT_QR_SIDE;c++)
  if(trial_qr.cells[r][c]&1)rect(qx+(c+4)*REPORT_SCALE,qy+(r+4)*REPORT_SCALE,REPORT_SCALE,REPORT_SCALE,0);
 int tx=x+239;
 text(tx,y+77,fb->acpi.rsdp_valid?"ACPI ROOT OK":"ACPI ROOT MISSING",1,0xe5e8f6);
 text(tx,y+96,fb->acpi.fadt_valid?"ACPI FADT OK":"ACPI FADT UNREADABLE",1,0xe5e8f6);
 text(tx,y+115,trial_status&TRIAL_8042?"PS2 ADVERTISED":fb->acpi.fadt_valid?"PS2 NOT ADVERTISED":"PS2 UNKNOWN",1,0xe5e8f6);
 const char*keys[]={"EFI KEYBOARD NOT EXPOSED","EFI KEYBOARD EXPOSED","EFI KEYBOARD TEST PASSED","EFI KEYBOARD NO TEST KEY"};
 text(tx,y+134,keys[fb->firmware_keyboard<=3?fb->firmware_keyboard:0],1,0xe5e8f6);
 text(tx,y+153,fb->firmware_pointer?"EFI POINTER EXPOSED":"EFI POINTER NOT EXPOSED",1,0xe5e8f6);
 text(tx,y+172,trial_status&TRIAL_KEY?"NATIVE KEY ACCEPTED":"NATIVE KEY WAITING",1,0xe5e8f6);
 text(tx,y+191,trial_status&TRIAL_MOUSE?"NATIVE POINTER MOVED":"NATIVE POINTER WAITING",1,0xe5e8f6);
 text(tx,y+210,d->hardware.usb?"USB CONTROLLER SEEN":"NO USB CONTROLLER SEEN",1,0xe5e8f6);
 text(tx,y+229,d->hardware.network?"NET CONTROLLER SEEN":"NO NET CONTROLLER SEEN",1,0xe5e8f6);
 text(x+18,y+288,"RUN LIGHT ABOVE SHOWS THE LOOP IS ALIVE",1,0xbfc4d9);
 text(x+18,y+309,"NO NETWORK SEND / NO KEYS OR PERSONAL DATA IN QR",1,0xbfc4d9);
}
static void trial_badge(void){
 unsigned s=trial_status;
 rect(272,7,138,26,0x1b2438);
 text(278,10,s&TRIAL_LOOP?"RUN":"BOOT",1,0xe5e8f6);
 rect(307,11,4,4,s&TRIAL_PULSE?0x70e0b1:0x394059);
 text(319,10,s&TRIAL_8042?"PS2 YES":"PS2 NO",1,0xbfc4d9);
 text(278,22,s&TRIAL_KEY?"KEY OK":"KEY WAIT",1,s&TRIAL_KEY?0x70e0b1:0xbfc4d9);
 text(340,22,s&TRIAL_MOUSE?"MOUSE OK":"MOUSE WAIT",1,s&TRIAL_MOUSE?0x70e0b1:0xbfc4d9);
}
#else
#define WORKSPACE_TITLE "VORAMNIA SOVEREIGNTY"
#endif
#ifdef VORAMNIA_FIRMWARE_DESKTOP
static const char*wifi_label(void){
 unsigned clock=(firmware_status&FW_CLOCK_MASK)>>FW_CLOCK_SHIFT;
 unsigned inspect=(firmware_status&FW_INSPECT_MASK)>>FW_INSPECT_SHIFT;
 switch(clock?clock:inspect){
 case IWL_CLOCK_READY:return "8265 CLOCK READY";
 case IWL_CLOCK_TIMEOUT:return "8265 CLOCK TIMEOUT";
 case IWL_CLOCK_NOT_FOUND:return "8265 CARD NOT FOUND";
 case IWL_CLOCK_MULTIPLE:return "8265 MATCH AMBIGUOUS";
 case IWL_CLOCK_DRIVER_BOUND:return "8265 FIRMWARE OWNER";
 case IWL_CLOCK_MASTER_ENABLED:return "8265 DMA ENABLED";
 case IWL_CLOCK_MAC_BUSY:return "8265 MAC BUSY";
 case IWL_CLOCK_CLAIM_FAILED:return "8265 CLAIM REFUSED";
 case IWL_CLOCK_WLAN_BOUND:return "8265 EFI WLAN ACTIVE";
 case IWL_CLOCK_OWNER_UNKNOWN:return "8265 OWNER UNKNOWN";
 case IWL_CLOCK_NO_BAR:return "8265 BAR UNAVAILABLE";
 case IWL_CLOCK_NO_MMIO:return "8265 ACCESS FAILED";
 case IWL_CLOCK_CLEANUP:return "8265 RESTART NEEDED";
 case IWL_CLOCK_UNAVAILABLE:return "8265 TEST UNAVAILABLE";
 default:return firmware_status&FW_WLAN?"EFI WI-FI FOUND":
  firmware_status&FW_8265_CSR?"8265 REGISTERS READ":firmware_status&FW_8265?"8265 WI-FI FOUND":"NO EFI WI-FI";
 }
}
static struct report_qr wifi_qr;
static unsigned wifi_qr_ok;
int graphics_wifi_report(const char*payload,size_t len){
 wifi_qr_ok=payload&&len&&report_qr_encode(&wifi_qr,payload,len);
 return wifi_qr_ok;
}
static void wifi_window(const struct desktop*d){
 const int x=(d->w-WIFI_W)/2,y=(d->h-WIFI_H)/2;
 const unsigned clock=(firmware_status&FW_CLOCK_MASK)>>FW_CLOCK_SHIFT;
 const unsigned inspect=(firmware_status&FW_INSPECT_MASK)>>FW_INSPECT_SHIFT;
 const unsigned state=clock?clock:inspect;
 rect(x,y,WIFI_W,WIFI_H,0x9c8bec);
 rect(x+1,y+1,WIFI_W-2,WIFI_H-2,0x161f31);
 rect(x+1,y+1,WIFI_W-2,WIFI_TITLE_H-1,0x332b50);
 text(x+20,y+15,"WI-FI DIAGNOSTICS",2,0xf2eeff);
 rect(x+WIFI_W-WIFI_CLOSE_W+4,y+7,WIFI_CLOSE_W-11,30,0x493c69);
 text(x+WIFI_W-WIFI_CLOSE_W+13,y+15,"X",2,0xf2eeff);
 if(firmware_status&FW_NET_REPORT){
  if(wifi_qr_ok){
   enum { SIDE=(REPORT_QR_SIDE+8)*4 };
   const int qx=x+22,qy=y+62;
   rect(qx,qy,SIDE,SIDE,0xffffff);
   for(unsigned row=0;row<REPORT_QR_SIDE;row++)
    for(unsigned col=0;col<REPORT_QR_SIDE;col++)
     if(wifi_qr.cells[row][col]&1)rect(qx+16+(int)col*4,qy+16+(int)row*4,4,4,0);
  }
  text(x+210,y+68,"OFFLINE REPORT",2,0xe5e8f6);
  text(x+210,y+102,"SCAN WITH YOUR PHONE CAMERA",1,0xc9c6df);
  text(x+210,y+122,"COPY THE TEXT INTO THE CHAT",1,0xc9c6df);
  text(x+210,y+158,"NO PASSWORDS OR PERSONAL DATA",1,0xafbdd9);
  text(x+210,y+177,"NOTHING IS SENT AUTOMATICALLY",1,0xafbdd9);
  text(x+22,y+237,"ESC BACK TO RESULT",1,0xc9c6df);
  return;
 }
 text(x+22,y+59,"TRIAL 10    NO NETWORK CONNECTION",1,0xc9c6df);
 rect(x+21,y+79,WIFI_W-42,78,0x0c1523);
 text(x+34,y+90,clock?"CLOCK TEST RESULT":"DETECTED HARDWARE",1,0xafbdd9);
 text(x+34,y+112,wifi_label(),2,state==IWL_CLOCK_READY?0x80d9c0:0xe5e8f6);
 const char*detail="THIS CHECK DOES NOT SCAN OR TRANSMIT";
 switch(state){
 case IWL_CLOCK_DRIVER_BOUND:detail="FIRMWARE HAS A DRIVER ON THE CARD";break;
 case IWL_CLOCK_MASTER_ENABLED:detail="PCI BUS MASTERING IS ALREADY ENABLED";break;
 case IWL_CLOCK_CLAIM_FAILED:detail="FIRMWARE REFUSED THE PCI CLAIM";break;
 case IWL_CLOCK_MAC_BUSY:detail="THE CARD HAS A MAC ACCESS REQUEST";break;
 case IWL_CLOCK_CLEANUP:detail="RESTART BEFORE TRYING AGAIN";break;
 case IWL_CLOCK_READY:detail="CLOCK RESPONDED / RADIO FIRMWARE NOT LOADED";break;
 case IWL_CLOCK_OWNER_UNKNOWN:detail="COULD NOT CHECK FIRMWARE OWNERSHIP";break;
 default:break;
 }
 text(x+34,y+139,detail,1,0xafbdd9);
 rect(x+WIFI_RUN_X,y+WIFI_RUN_Y,WIFI_RUN_W,WIFI_RUN_H,clock?0x273347:0x394a78);
 text(x+WIFI_RUN_X+11,y+WIFI_RUN_Y+12,clock?"TEST COMPLETE":"RUN CLOCK TEST",2,clock?0xbfc4d9:0xf3f4ff);
 if(clock){
  rect(x+WIFI_REPORT_X,y+WIFI_RUN_Y,WIFI_REPORT_W,WIFI_RUN_H,0x394a78);
  text(x+WIFI_REPORT_X+12,y+WIFI_RUN_Y+12,"SHOW REPORT",2,0xf3f4ff);
 }
 text(x+22,y+236,clock?"L SHOW REPORT / ESC CLOSE":"W RUNS THE TEST ONCE / ESC CLOSES THIS WINDOW",1,0xc9c6df);
}

#endif
static void scene(const struct desktop*d){int w=d->w,h=d->h;wallpaper(w,h);rect(0,0,w,TOP_H,0x101525);rect(0,TOP_H-1,w,1,0x454065);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(firmware_status&FW_DESKTOP){
  text(16,12,"VORA FIRMWARE DESKTOP",2,0xe8e5ff);
  rect(272,7,138,26,0x1b2438);
  text(278,10,wifi_label(),1,0xbfc4d9);
  text(278,22,firmware_status&FW_KEY?"KEY OK":"KEY WAIT",1,firmware_status&FW_KEY?0x70e0b1:0xbfc4d9);
  text(340,22,firmware_status&FW_POINTER?"MOTION OK":"MOTION WAIT",1,firmware_status&FW_POINTER?0x70e0b1:0xbfc4d9);
  if(d->w>=800)text(414,22,firmware_status&FW_CLICK?"CLICK OK":"CLICK WAIT",1,firmware_status&FW_CLICK?0x70e0b1:0xbfc4d9);
 }else
#endif
 {
  text(16,12,WORKSPACE_TITLE,2,0xe8e5ff);
#ifdef VORAMNIA_USB_TRIAL
  trial_badge();
#endif
 }
 rect(w-SETTINGS_BUTTON_W,4,SETTINGS_BUTTON_W-4,32,0x1b2438);text(w-SETTINGS_BUTTON_W+12,12,"SETTINGS",2,0xe5e8f6);rect(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W,4,NOTES_BUTTON_W-4,32,0x1b2438);text(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W+8,12,"NOTES",2,0xe5e8f6);for(int i=0;i<ICON_COUNT;i++)if(i!=d->selected)icon_draw(d,i);icon_draw(d,d->selected);rect(0,h-BOTTOM_H,w,BOTTOM_H,0x101525);rect(0,h-BOTTOM_H,w,1,0x454065);text(12,h-25,"X:",2,0x9d9aba);number(38,h-25,d->icons[d->selected].x,0xffffff);text(100,h-25,"Y:",2,0x9d9aba);number(126,h-25,d->icons[d->selected].y,0xffffff);text(190,h-25,"STEP:",2,0x9d9aba);number(252,h-25,d->step,0xffffff);text(300,h-25,"TAB SELECT / ARROWS MOVE",1,0xbfc4d9);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(firmware_status&FW_DESKTOP)
  text(300,h-13,firmware_status&FW_NATIVE_PROMPT?"INPUT MAY STOP / N TO CONTINUE / ESC CANCEL":
   firmware_status&FW_NET_OPEN?"WI-FI DIAGNOSTICS / ESC CLOSE":
   "F3 SETTINGS / F4 WI-FI TEST / F5 NOTES / F8",1,0xbfc4d9);
 else
#endif
 text(300,h-13,"SPACE STEP / HOME RESET / F2 SAVE",1,0xbfc4d9);
#ifdef VORAMNIA_USB_TRIAL
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(!(firmware_status&FW_DESKTOP))
#endif
 report_draw(d);
#endif
 if(d->settings_open)settings_draw(d);
 if(d->notes_open)notes_draw(d);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(firmware_status&FW_NET_OPEN)wifi_window(d);
#endif
 if(d->mouse_visible){for(int j=0;j<15;j++){int n=j<10?j/2+2:2;rect(d->mx,d->my+j,n,1,0x101525);if(n>2)rect(d->mx+1,d->my+j,n-2,1,0xffffff);}}}
static void region(const struct desktop*d,int x,int y,int w,int h){
 cx0=x<0?0:x;cy0=y<0?0:y;cx1=x+w>d->w?d->w:x+w;cy1=y+h>d->h?d->h:y+h;
 if(cx0>=cx1||cy0>=cy1)return;
 scene(d);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 /* Scanout sees the finished region, never the wallpaper, panels and
  * text presented in succession. No assumption about vblank timing. */
 if(composite){
  volatile uint32_t*screen=(volatile uint32_t*)(uintptr_t)fb->framebuffer;
  for(int row=cy0;row<cy1;row++){
   const uint32_t*src=composite+(size_t)row*composite_stride;
   volatile uint32_t*dst=screen+(size_t)row*fb->stride;
   for(int col=cx0;col<cx1;col++)dst[col]=src[col];
  }
 }
#endif
}
#ifdef VORAMNIA_USB_TRIAL
void draw_trial_status(const struct boot_info*b,const struct desktop*d,unsigned status){
 if(trial_status==status)return;
 unsigned changed=(trial_status^status)&~TRIAL_PULSE;
 trial_status=status;fb=b;
 region(d,272,7,138,26);
 if(changed){
  report_update(d);
  region(d,report_x(d),report_y(d),REPORT_W,REPORT_H);
 }
}
#endif
#ifdef VORAMNIA_FIRMWARE_DESKTOP
void draw_firmware_status(const struct boot_info*b,const struct desktop*d,unsigned flags){
 if(flags==firmware_status)return;
 const unsigned changed=flags^firmware_status;
 const unsigned prompt=changed&(FW_NATIVE_PROMPT|FW_NET_OPEN);
 firmware_status=flags;fb=b;
 region(d,0,0,d->w,TOP_H);
 if(prompt)region(d,0,d->h-BOTTOM_H,d->w,BOTTOM_H);
 if((changed&(FW_NET_OPEN|FW_NET_REPORT))||((flags&FW_NET_OPEN)&&(changed&(FW_CLOCK_MASK|FW_INSPECT_MASK))))
  region(d,(d->w-WIFI_W)/2,(d->h-WIFI_H)/2,WIFI_W,WIFI_H);
}
#endif
void draw_desktop(const struct boot_info*b,const struct desktop*d){fb=b;writes=0;region(d,0,0,d->w,d->h);}
void redraw_desktop(const struct boot_info*b,const struct desktop*old,const struct desktop*d){if(old->w!=d->w||old->h!=d->h){draw_desktop(b,d);return;}fb=b;writes=0;
#ifdef VORAMNIA_USB_TRIAL
#ifdef VORAMNIA_FIRMWARE_DESKTOP
 if(!(firmware_status&FW_DESKTOP))
#endif
 if(old->notes_open!=d->notes_open||old->settings_open!=d->settings_open)
  region(d,report_x(d),report_y(d),REPORT_W,REPORT_H);
#endif
 if(old->notes_open!=d->notes_open||(d->notes_open&&(old->note.length!=d->note.length||old->notes_status!=d->notes_status)))region(d,(d->w-NOTES_W)/2,(d->h-NOTES_H)/2,NOTES_W,NOTES_H);
 if(old->settings_open!=d->settings_open||(d->settings_open&&(old->settings_page!=d->settings_page||old->update_check_result!=d->update_check_result||old->offline.status!=d->offline.status||old->offline.version.major!=d->offline.version.major||old->offline.version.minor!=d->offline.version.minor||old->offline.version.patch!=d->offline.version.patch||old->step!=d->step)))region(d,(d->w-SETTINGS_W)/2,(d->h-SETTINGS_H)/2,SETTINGS_W,SETTINGS_H);
 for(int i=0;i<ICON_COUNT;i++){int moved=old->icons[i].x!=d->icons[i].x||old->icons[i].y!=d->icons[i].y;int sel=(i==old->selected)!=(i==d->selected);if(moved||sel){region(d,old->icons[i].x,old->icons[i].y,ICON_W,ICON_H);if(moved)region(d,d->icons[i].x,d->icons[i].y,ICON_W,ICON_H);}}if(old->selected!=d->selected||old->step!=d->step||old->icons[old->selected].x!=d->icons[d->selected].x||old->icons[old->selected].y!=d->icons[d->selected].y)region(d,0,d->h-BOTTOM_H,d->w,BOTTOM_H);if(old->mouse_visible!=d->mouse_visible||old->mx!=d->mx||old->my!=d->my){if(old->mouse_visible)region(d,old->mx,old->my,8,15);if(d->mouse_visible)region(d,d->mx,d->my,8,15);}}
