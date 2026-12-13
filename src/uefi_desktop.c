#include "uefi_desktop.h"
#ifdef VORA_USB_FILES
#include "uefi_files.h"
#endif
enum { SCAN_UP=1, SCAN_DOWN=2, SCAN_RIGHT=3, SCAN_LEFT=4, SCAN_HOME=5,
       SCAN_F3=13, SCAN_F4=14, SCAN_F5=15, SCAN_F8=18, SCAN_ESCAPE=23 };

int efi_pointer_pixel(uint64_t val,uint64_t min,uint64_t max,int pixels,int*out){
 if(!out||max<=min||max-min>UINT32_MAX||pixels<1||pixels>16384)return 0;
 if(val<min)val=min;
 if(val>max)val=max;
 *out=(int)((val-min)*(uint64_t)(pixels-1)/(max-min));
 return 1;
}
unsigned efi_absolute_sample(struct efi_absolute_track*t,int x,int y,unsigned contact){
 if(!contact){
  unsigned release=t->moving?EFI_ABS_RELEASE:0;
  t->contact=t->moving=0;
  return release;
 }
 if(!t->contact){t->x=x;t->y=y;t->contact=1;return 0;}
 if(t->x==x&&t->y==y)return 0;
 t->x=x;t->y=y;
 if(t->moving)return EFI_ABS_MOVE;
 t->moving=1;
 return EFI_ABS_MOVE|EFI_ABS_PRESS;
}
enum efi_desktop_key efi_desktop_apply_key(struct desktop*d,uint16_t scan,uint16_t ch){
 
#ifdef VORA_USB_FILES
 if(scan==22){if(!d->notes_open&&!d->settings_open)fm_toggle(&d->files);return EFI_DESK_APPLIED;}
 if(d->files.open){
  switch(scan){
  case SCAN_UP:fm_key(&d->files,FM_UP);break;
  case SCAN_DOWN:fm_key(&d->files,FM_DOWN);break;
  case SCAN_ESCAPE:fm_key(&d->files,FM_BACK);break;
  case 8:fm_key(&d->files,FM_REMOVE);break;
  case 12:fm_key(&d->files,FM_SAVE);break;
  case 19:fm_key(&d->files,FM_NEW);break;
  case 20:fm_key(&d->files,FM_FOLDER);break;
  case 21:fm_key(&d->files,FM_NAME);break;
  case 0:if(ch=='\r')ch='\n';if(ch<=127)fm_char(&d->files,(unsigned char)ch);break;
  default:return EFI_DESK_IGNORED;
  }return EFI_DESK_APPLIED;
 }
#endif
 if(scan==SCAN_F8)return EFI_DESK_NATIVE;
 if(d->notes_open&&!scan){
  if(ch=='\r')ch='\n';
  if(ch==0x2018||ch==0x2019)ch=39;
  if(ch==0x201c||ch==0x201d)ch=34;
  if(ch==0x2013||ch==0x2014)ch='-';
  if(ch<=127&&desktop_note_char(d,(unsigned char)ch))return EFI_DESK_APPLIED;
  return EFI_DESK_IGNORED;
 }
 enum action a;
 switch(scan){
 case SCAN_UP:a=UP;break;
 case SCAN_DOWN:a=DOWN;break;
 case SCAN_RIGHT:a=RIGHT;break;
 case SCAN_LEFT:a=LEFT;break;
 case SCAN_HOME:a=RESET;break;
 case SCAN_F3:a=SETTINGS;break;
 case SCAN_F5:a=NOTES;break;
 case SCAN_ESCAPE:a=CLOSE_SETTINGS;break;
 case 0:
  if(ch=='\t')a=NEXT;
  else if(ch==' ')a=STEP;
  else return EFI_DESK_IGNORED;
  break;
 default:return EFI_DESK_IGNORED;
 }
 desktop_action(d,a);
 return EFI_DESK_APPLIED;
}

#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "graphics.h"
#include "uefi_usb_mouse.h"
#include "iwl8265_probe.h"
/* UEFI console ABI, supported only before ExitBootServices. */
struct key {uint16_t scan,unicode;};
struct text_in {
 void*reset;
 status (*read)(struct text_in*,struct key*);
 handle event;
};
struct relative_state {int32_t x,y,z;uint8_t left,right;};
struct relative_pointer {
 void*reset;
 status (*get)(struct relative_pointer*,struct relative_state*);
 handle event;
 const void*mode;
};
struct absolute_state {uint64_t x,y,z;uint32_t buttons;};
struct absolute_mode {uint64_t minx,miny,minz,maxx,maxy,maxz;uint32_t attributes;};
struct absolute_pointer {
 void*reset;
 status (*get)(struct absolute_pointer*,struct absolute_state*);
 handle event;
 const struct absolute_mode*mode;
};
_Static_assert(sizeof(struct relative_state)==16,"UEFI simple pointer state ABI");
_Static_assert(offsetof(struct absolute_state,buttons)==24,"UEFI absolute pointer state ABI");
_Static_assert(offsetof(struct absolute_pointer,mode)==24,"UEFI absolute pointer ABI");
typedef status (*efi_delay)(size_t);
typedef status (*find_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*get_protocol)(handle,const struct guid*,void**);
typedef status (*free_pool_fn)(void*);
typedef status (*allocate_pool_fn)(unsigned,size_t,void**);
enum { POINTER_MAX=12 };
struct pointer_entry {void*protocol; unsigned buttons; struct efi_absolute_track track;};
struct pointer_set {
 struct pointer_entry list[POINTER_MAX],console;
 unsigned used;
};
static struct guid rel_id={0x31878c87,0x0b75,0x11d5,{0x9a,0x4f,0,0x90,0x27,0x3f,0xc1,0x4d}};
static struct guid abs_id={0x8d59d32b,0xc655,0x4ae9,{0x9b,0x15,0xf2,0x59,0x04,0x99,0x2a,0x43}};
static struct guid wifi1={0x0da55bc9,0x45f8,0x4bb4,{0x87,0x19,0x52,0x24,0xf1,0x8a,0x4d,0x45}};
static struct guid wifi2={0x1b0fb9bf,0x699d,0x4fdd,{0xa7,0xc3,0x25,0x46,0x68,0x1b,0xf6,0x3b}};
/* Static snapshots avoid an oversized EFI stack and compiler-emitted libc calls. */
static struct desktop view,previous;
#ifdef VORA_USB_FILES
static vf_store user_volume,user_scratch;
#endif
static void snapshot(void){
 unsigned char*d=(unsigned char*)&previous;const unsigned char*s=(const unsigned char*)&view;
 for(size_t i=0;i<sizeof view;i++)d[i]=s[i];
}
static void* resolve_protocol(struct system_table*s,struct guid*id){
 void*p=0;locate_fn fn=(locate_fn)s->boot->fn[37];
 return fn&&fn(id,0,&p)==0?p:0;
}
static void fetch_pointers(struct system_table*s,struct guid*id,struct pointer_set*set){
 struct boot_services*b=s->boot;
 set->used=0;
 set->console=(struct pointer_entry){0};
 if(!b->fn[36]||!b->fn[16]||!b->fn[6]){
  set->console.protocol=resolve_protocol(s,id);
  return;
 }
 size_t count=0;handle*handles=0;
 if(((find_handles)b->fn[36])(2,id,0,&count,&handles)!=0||!handles)return;
 for(size_t i=0;i<count&&i<128;i++){
  void*p=0;
  if(((get_protocol)b->fn[16])(handles[i],id,&p)!=0||!p)continue;
  if(handles[i]==s->cin||handles[i]==s->cout){set->console.protocol=p;continue;}
  if(set->used==POINTER_MAX)continue;
  unsigned j=0;
  while(j<set->used&&set->list[j].protocol!=p)j++;
  if(j==set->used)set->list[set->used++]=(struct pointer_entry){.protocol=p};
 }
 for(unsigned i=0;i<set->used;i++)
  if(set->list[i].protocol==set->console.protocol)set->console.protocol=0;
 ((free_pool_fn)b->fn[6])(handles);
}
static int bounded_delta(int32_t v){return v<-32768?-32768:v>32768?32768:v;}
static int read_relative(struct pointer_entry*e,int*dx,int*dy){
 struct relative_pointer*r=e->protocol;
 struct relative_state data={0};
 if(!r||!r->get||r->get(r,&data)!=0)return 0;
 *dx+=bounded_delta(data.x);*dy+=bounded_delta(data.y);
 e->buttons=(unsigned)!!data.left|((unsigned)!!data.right<<1);
 return 1;
}
static unsigned relative_frame(struct pointer_set*set,struct efi_usb_mouse*usb,
                               unsigned*usb_buttons,int*dx,int*dy){
 int found=0;
 unsigned buttons=0;
 for(unsigned i=0;i<set->used;i++){
  found|=read_relative(&set->list[i],dx,dy);
  buttons|=set->list[i].buttons;
 }
 /* A console splitter may truncate small deltas or combine several devices.
  * Read the unscaled physical interfaces first, avoid consuming one twice. */
 if(found)set->console.buttons=0;
 else read_relative(&set->console,dx,dy);
 int x,y;unsigned state;
 if(efi_usb_mouse_poll(usb,&x,&y,&state)){*dx+=x;*dy+=y;*usb_buttons=state;}
 return buttons|set->console.buttons|*usb_buttons;
}
static unsigned read_absolute(struct pointer_entry*e,int*dx,int*dy,int*valid){
 struct absolute_pointer*a=e->protocol;
 struct absolute_state data={0};
 if(!a||!a->get||!a->mode||a->get(a,&data)!=0)return 0;
 *valid=1;
 int x=0,y=0;
 unsigned contact=(data.buttons&1)!=0 &&
  data.x>=a->mode->minx&&data.x<=a->mode->maxx&&
  data.y>=a->mode->miny&&data.y<=a->mode->maxy&&
  efi_pointer_pixel(data.x,a->mode->minx,a->mode->maxx,view.w,&x)&&
  efi_pointer_pixel(data.y,a->mode->miny,a->mode->maxy,view.h,&y);
 unsigned result=efi_absolute_sample(&e->track,x,y,contact);
 if(result&EFI_ABS_MOVE){*dx=x-view.mx;*dy=y-view.my;}
 return result;
}
static unsigned absolute_frame(struct pointer_set*set,struct pointer_entry**active,
                               int*dx,int*dy){
 int seen=0;
 unsigned result=0;
 for(unsigned i=0;i<=set->used;i++){
  if(i==set->used&&seen&&*active!=&set->console)break;
  struct pointer_entry*e=i<set->used?&set->list[i]:&set->console;
  int x=0,y=0;
  unsigned value=read_absolute(e,&x,&y,&seen);
  if(*active==e){
   if(value&EFI_ABS_RELEASE)*active=0;
   result=value;
   *dx=x;*dy=y;
  }else if(!*active&&!result&&(value&EFI_ABS_MOVE)){
   *active=e;result=value|EFI_ABS_PRESS;*dx=x;*dy=y;
  }
 }
 return result;
}
static void reset_absolute(struct pointer_set*set){
 for(unsigned i=0;i<set->used;i++)set->list[i].track.moving=set->list[i].track.contact=0;
 set->console.track.contact=set->console.track.moving=0;
}
static void run_wifi_check(handle image,struct system_table*s,unsigned*flags){
 if(*flags&FW_CLOCK_MASK)return;
 enum iwl8265_clock_result r=(*flags&FW_WLAN)?IWL_CLOCK_WLAN_BOUND:efi_iwl8265_clock_test(image,s);
 *flags|=(unsigned)r<<FW_CLOCK_SHIFT;
}
static void open_wifi_report(struct system_table*s,unsigned*flags){
 const unsigned result=(*flags&FW_CLOCK_MASK)>>FW_CLOCK_SHIFT;
 if(!result)return;
 struct iwl8265_report r;
 char payload[IWL_REPORT_TEXT_CAP];
 efi_iwl8265_report(s,&r);
 const size_t len=iwl8265_report_text(payload,sizeof payload,(enum iwl8265_clock_result)result,&r);
 if(len&&graphics_wifi_report(payload,len))*flags|=FW_NET_REPORT;
}
static int coord(int initial,int delta,int limit){
 int v=initial+delta;
 return v<0?0:v>=limit?limit-1:v;
}
static void apply_pointer(handle image,struct system_table*s,int dx,int dy,unsigned buttons,unsigned*flags){
 if(!dx&&!dy&&buttons==view.buttons)return;
 const int x=view.mx,y=view.my;
 const int mx=coord(x,dx,view.w),my=coord(y,dy,view.h);
 const int pressed=(buttons&1)&&!(view.buttons&1);
 if(buttons&~view.buttons)*flags|=FW_CLICK;
 const int badge=pressed&&mx>=272&&mx<410&&my>=7&&my<33;
 if((*flags&FW_NET_OPEN)||badge){
  view.mx=mx;view.my=my;view.mouse_visible=1;view.buttons=buttons;view.drag=-1;
  if(badge){
   *flags&=~(FW_NATIVE_PROMPT|FW_NET_REPORT);
   *flags^=FW_NET_OPEN;
  }else if(pressed){
   int px=mx-(view.w-WIFI_W)/2,py=my-(view.h-WIFI_H)/2;
   if(px>=WIFI_W-WIFI_CLOSE_W&&px<WIFI_W&&py>=0&&py<WIFI_TITLE_H)*flags&=~(FW_NET_OPEN|FW_NET_REPORT);
   else if(!(*flags&FW_NET_REPORT)&&px>=WIFI_REPORT_X&&px<WIFI_REPORT_X+WIFI_REPORT_W&&
      py>=WIFI_RUN_Y&&py<WIFI_RUN_Y+WIFI_RUN_H)open_wifi_report(s,flags);
   else if(!(*flags&FW_NET_REPORT)&&px>=WIFI_RUN_X&&px<WIFI_RUN_X+WIFI_RUN_W&&py>=WIFI_RUN_Y&&py<WIFI_RUN_Y+WIFI_RUN_H)
    run_wifi_check(image,s,flags);
  }
 }else desktop_mouse(&view,dx,dy,buttons);
 if(view.mx!=x||view.my!=y)*flags|=FW_POINTER;
}
void efi_input_desktop(handle image,struct system_table*s,const struct boot_info*b){
 struct text_in*in=s->conin;
 efi_delay delay=(efi_delay)s->boot->fn[28];
 if(!delay)return;
 struct pointer_set rel,abs;
 fetch_pointers(s,&rel_id,&rel);
 fetch_pointers(s,&abs_id,&abs);
 struct efi_usb_mouse direct;
 efi_usb_mouse_open(s,&direct);
 if((!in||!in->read)&&!rel.used&&!rel.console.protocol&&!abs.used&&!abs.console.protocol&&!direct.io)return;
 unsigned flags=FW_DESKTOP|(resolve_protocol(s,&wifi2)||resolve_protocol(s,&wifi1)?FW_WLAN:0);
 enum iwl8265_probe_state wifi=efi_iwl8265_probe(s);
 if(wifi>=IWL_FOUND)flags|=FW_8265;
 if(wifi==IWL_REGISTERS_READ)flags|=FW_8265_CSR;
 if(wifi>=IWL_FOUND&&!(flags&FW_WLAN))flags|=(unsigned)efi_iwl8265_inspect(s)<<FW_INSPECT_SHIFT;
 if(s->conout&&s->conout->output){
  if(direct.io)s->conout->output(s->conout,L"Voramnia Trial 10: USB boot mouse interface ready.\r\n");
  if(rel.used||rel.console.protocol)s->conout->output(s->conout,L"Voramnia Trial 10: firmware relative pointer interface found.\r\n");
  if(abs.used||abs.console.protocol)s->conout->output(s->conout,L"Voramnia Trial 10: firmware absolute pointer interface found.\r\n");
  s->conout->output(s->conout,L"Voramnia Trial 10: entering firmware input desktop.\r\n");
 }
 /* Allocate only ordinary Boot Services memory; do not use GOP's framebuffer
  * as a scratch surface. Cap this at 64 MiB and leave a no-allocation path. */
 void*scratch=0;
 uint64_t bytes=(uint64_t)b->width*b->height*sizeof(uint32_t);
 if(bytes&&bytes<=64u*1024*1024&&s->boot->fn[5]&&s->boot->fn[6]&&
    ((allocate_pool_fn)s->boot->fn[5])(4,(size_t)bytes,&scratch)==0&&scratch)
  graphics_firmware_buffer(scratch,b->width);
 else scratch=0;
 desktop_init(&view,b->width,b->height);
#ifdef VORA_USB_FILES
 efi_files file_handle;vf_io file_io;
 int file_open=efi_files_open(&file_handle,image,s,&file_io);
 if(file_open&&vf_mount(&user_volume,&user_scratch,&file_io)==1){fm_bind(&view.files,&user_volume);}
#endif
 draw_firmware_status(b,&view,flags);
 draw_desktop(b,&view);
 struct pointer_entry*absolute_drag=0;
 unsigned relative_recent=0,relative_buttons=0,usb_buttons=0;
 for(;;){
  snapshot();
  if(in&&in->read){
   struct key key={0};
   if(in->read(in,&key)==0){
    if(key.scan==SCAN_F4
#ifdef VORA_USB_FILES
       &&!view.files.open
#endif
       ){
     flags=(flags&~(FW_NATIVE_PROMPT|FW_NET_REPORT))^FW_NET_OPEN;
     flags|=FW_KEY;
     view.drag=-1;
    }else if(flags&FW_NET_OPEN){
     if(key.scan==SCAN_ESCAPE){
      if(flags&FW_NET_REPORT)flags&=~FW_NET_REPORT;
      else flags&=~FW_NET_OPEN;
     }else if(!(flags&FW_NET_REPORT)&&!key.scan){
      if(key.unicode=='w'||key.unicode=='W')run_wifi_check(image,s,&flags);
      else if(key.unicode=='l'||key.unicode=='L')open_wifi_report(s,&flags);
     }
    }else if(flags&FW_NATIVE_PROMPT){
     flags&=~FW_NATIVE_PROMPT;
     if(!key.scan&&(key.unicode=='n'||key.unicode=='N')&&
        ((flags&FW_CLOCK_MASK)>>FW_CLOCK_SHIFT)!=IWL_CLOCK_CLEANUP)break;
    }else{
     enum efi_desktop_key result=efi_desktop_apply_key(&view,key.scan,key.unicode);
     if(result==EFI_DESK_NATIVE)flags|=FW_NATIVE_PROMPT|FW_KEY;
     if(result==EFI_DESK_APPLIED)flags|=FW_KEY;
    }
   }
  }
  int dx=0,dy=0;
  unsigned buttons=relative_frame(&rel,&direct,&usb_buttons,&dx,&dy);
  if(dx||dy||buttons!=relative_buttons){
   relative_recent=24;
   if(absolute_drag)apply_pointer(image,s,0,0,0,&flags);
   absolute_drag=0;
   reset_absolute(&abs);
   apply_pointer(image,s,dx,dy,buttons,&flags);
  }else if(!buttons&&!relative_recent){
   unsigned result=absolute_frame(&abs,&absolute_drag,&dx,&dy);
   if(result)apply_pointer(image,s,dx,dy,absolute_drag?1u:0u,&flags);
  }
  relative_buttons=buttons;
  if(relative_recent)relative_recent--;
#ifdef VORA_USB_FILES
  if(view.files.save_pending){view.files.save_pending=0;view.files.status=file_open&&view.files.store&&vf_save(&user_volume,&user_scratch,&file_io)?1u:3u;view.files.revision++;}
#endif
  redraw_desktop(b,&previous,&view);
  draw_firmware_status(b,&view,flags);
  if(delay(5000)!=0)break;
 }
#ifdef VORA_USB_FILES
 if(file_open)efi_files_close(&file_handle);
#endif
 efi_usb_mouse_close(&direct);
 graphics_firmware_buffer(0,0);
 if(scratch)((free_pool_fn)s->boot->fn[6])(scratch);
 draw_firmware_status(b,&view,0);
}
#endif
