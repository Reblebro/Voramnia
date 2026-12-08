#include "uefi_desktop.h"
enum { SCAN_UP=1, SCAN_DOWN=2, SCAN_RIGHT=3, SCAN_LEFT=4, SCAN_HOME=5,
       SCAN_F3=13, SCAN_F5=15, SCAN_F8=18, SCAN_ESCAPE=23 };

int efi_pointer_pixel(uint64_t val,uint64_t min,uint64_t max,int pixels,int*out){
 if(!out||max<=min||max-min>UINT32_MAX||pixels<1||pixels>16384)return 0;
 if(val<min)val=min;
 if(val>max)val=max;
 *out=(int)((val-min)*(uint64_t)(pixels-1)/(max-min));
 return 1;
}
enum efi_desktop_key efi_desktop_apply_key(struct desktop*d,uint16_t scan,uint16_t ch){
 if(scan==SCAN_F8)return EFI_DESK_NATIVE;
 if(d->notes_open&&!scan){
  if(ch=='\r')ch='\n';
  if(ch>='a'&&ch<='z')ch-='a'-'A';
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
enum { POINTER_MAX=12 };
struct pointer_set {void*list[POINTER_MAX];unsigned used;};
static struct guid rel_id={0x31878c87,0x0b75,0x11d5,{0x9a,0x4f,0,0x90,0x27,0x3f,0xc1,0x4d}};
static struct guid abs_id={0x8d59d32b,0xc655,0x4ae9,{0x9b,0x15,0xf2,0x59,0x04,0x99,0x2a,0x43}};
static struct guid wifi1={0x0da55bc9,0x45f8,0x4bb4,{0x87,0x19,0x52,0x24,0xf1,0x8a,0x4d,0x45}};
static struct guid wifi2={0x1b0fb9bf,0x699d,0x4fdd,{0xa7,0xc3,0x25,0x46,0x68,0x1b,0xf6,0x3b}};
/* Static snapshots avoid an oversized EFI stack and compiler-emitted libc calls. */
static struct desktop view,previous;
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
 if(!b->fn[36]||!b->fn[16]||!b->fn[6]){
  void*p=resolve_protocol(s,id);
  if(p)set->list[set->used++]=p;
  return;
 }
 size_t count=0;handle*handles=0;
 if(((find_handles)b->fn[36])(2,id,0,&count,&handles)!=0||!handles)return;
 for(size_t i=0;i<count&&i<POINTER_MAX;i++){
  void*p=0;
  if(((get_protocol)b->fn[16])(handles[i],id,&p)==0&&p)
   set->list[set->used++]=p;
 }
 ((free_pool_fn)b->fn[6])(handles);
}
static int pointer_event(const struct pointer_set*rel,const struct pointer_set*abs,int*dx,int*dy,unsigned*buttons){
 for(unsigned i=0;i<abs->used;i++){
  struct absolute_pointer*a=abs->list[i];
  if(!a->get||!a->mode)continue;
  struct absolute_state data;
  if(a->get(a,&data)==0){
   int x,y;
   if(efi_pointer_pixel(data.x,a->mode->minx,a->mode->maxx,view.w,&x)&&
      efi_pointer_pixel(data.y,a->mode->miny,a->mode->maxy,view.h,&y)){
    *dx=x-view.mx;*dy=y-view.my;*buttons=data.buttons&3;
    if(*dx||*dy||*buttons!=view.buttons)return 1;
   }
  }
 }
 for(unsigned i=0;i<rel->used;i++){
  struct relative_pointer*r=rel->list[i];
  if(!r->get)continue;
  struct relative_state data;
  if(r->get(r,&data)==0){
   *dx=data.x;*dy=data.y;*buttons=!!data.left|(!!data.right<<1);
   if(*dx||*dy||*buttons!=view.buttons)return 1;
  }
 }
 return 0;
}
void efi_input_desktop(struct system_table*s,const struct boot_info*b){
 struct text_in*in=s->conin;
 efi_delay delay=(efi_delay)s->boot->fn[28];
 if(!delay)return;
 struct pointer_set rel,abs;
 fetch_pointers(s,&rel_id,&rel);
 fetch_pointers(s,&abs_id,&abs);
 struct efi_usb_mouse direct;
 efi_usb_mouse_open(s,&direct);
 if((!in||!in->read)&&!rel.used&&!abs.used&&!direct.io)return;
 unsigned flags=FW_DESKTOP|(resolve_protocol(s,&wifi2)||resolve_protocol(s,&wifi1)?FW_WLAN:0);
 enum iwl8265_probe_state wifi=efi_iwl8265_probe(s);
 if(wifi>=IWL_FOUND)flags|=FW_8265;
 if(wifi==IWL_REGISTERS_READ)flags|=FW_8265_CSR;
 if(s->conout&&s->conout->output){
  if(direct.io)s->conout->output(s->conout,L"Voramnia Trial 6: USB boot mouse interface ready.\r\n");
  if(rel.used)s->conout->output(s->conout,L"Voramnia Trial 6: firmware relative pointer interface found.\r\n");
  if(abs.used)s->conout->output(s->conout,L"Voramnia Trial 6: firmware absolute pointer interface found.\r\n");
  s->conout->output(s->conout,L"Voramnia Trial 6: entering firmware input desktop.\r\n");
 }
 desktop_init(&view,b->width,b->height);
 draw_firmware_status(b,&view,flags);
 draw_desktop(b,&view);
 for(;;){
  snapshot();
  if(in&&in->read){
   struct key key;
   if(in->read(in,&key)==0){
    enum efi_desktop_key result=efi_desktop_apply_key(&view,key.scan,key.unicode);
    if(result==EFI_DESK_NATIVE)break;
    if(result==EFI_DESK_APPLIED)flags|=FW_KEY;
   }
  }
  int dx,dy;unsigned buttons;
  int got=pointer_event(&rel,&abs,&dx,&dy,&buttons);
  if(!got||!(dx||dy||buttons!=view.buttons))
   got=efi_usb_mouse_poll(&direct,&dx,&dy,&buttons);
  if(got&&(dx||dy||buttons!=view.buttons)){
   desktop_mouse(&view,dx,dy,buttons);
   flags|=FW_POINTER;
  }
  redraw_desktop(b,&previous,&view);
  draw_firmware_status(b,&view,flags);
  if(delay(5000)!=0)break;
 }
 efi_usb_mouse_close(&direct);
 draw_firmware_status(b,&view,0);
}
#endif
