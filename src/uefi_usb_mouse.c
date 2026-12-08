#include "uefi_usb_mouse.h"
/* UEFI USB I/O, restricted to unclaimed HID boot mouse interfaces. */
enum { BS_FREE_POOL=6, BS_HANDLE_PROTOCOL=16, BS_OPEN_INFO=34, BS_LOCATE_HANDLES=36,
       USB_FIND_PROTOCOL=2, USB_GET_PROTOCOL=3, USB_SET_PROTOCOL=11,
       USB_DATA_IN=0, USB_NO_DATA=2, EFI_BY_DRIVER=0x10, EFI_EXCLUSIVE=0x20 };
struct request {uint8_t type,request;uint16_t value,index,length;};
struct usb_protocol {
 status (*control)(struct usb_protocol*,struct request*,unsigned,uint32_t,void*,size_t,uint32_t*);
 void*bulk,*async_interrupt;
 status (*sync_interrupt)(struct usb_protocol*,uint8_t,void*,size_t*,size_t,uint32_t*);
 void*iso,*async_iso,*device,*configuration;
 status (*interface)(struct usb_protocol*,void*);
 status (*endpoint)(struct usb_protocol*,uint8_t,void*);
};
typedef status (*locate_handles)(unsigned,const struct guid*,void*,size_t*,handle**);
typedef status (*free_pool)(void*);
typedef status (*get_on_handle)(handle,const struct guid*,void**);
struct opened {handle agent,controller;uint32_t attributes,count;};
typedef status (*get_opened)(handle,const struct guid*,struct opened**,size_t*);
_Static_assert(sizeof(struct request)==8,"USB control request ABI");
_Static_assert(offsetof(struct usb_protocol,interface)==64,"USB I/O ABI");
_Static_assert(sizeof(struct opened)==24,"UEFI handle information ABI");
static const struct guid usb_id={0x2b2f68d6,0x0cd2,0x44cf,{0x8e,0x8b,0xbb,0xa2,0x0b,0x1b,0x5b,0x75}};

static int unclaimed(struct boot_services*b,handle dev){
 struct opened*items=0;size_t count=0;
 if(((get_opened)b->fn[BS_OPEN_INFO])(dev,&usb_id,&items,&count)!=0)return 0;
 int free=(!count||items)&&count<=128;
 for(size_t i=0;free&&i<count;i++)
  if(items[i].attributes&(EFI_BY_DRIVER|EFI_EXCLUSIVE))free=0;
 if(items)((free_pool)b->fn[BS_FREE_POOL])(items);
 return free;
}

static int control_protocol(struct usb_protocol*p,uint8_t ifc,uint8_t*value,int get){
 struct request req={get?0xa1:0x21,get?USB_GET_PROTOCOL:USB_SET_PROTOCOL,
                     (uint16_t)(get?0:*value),ifc,(uint16_t)(get?1:0)};
 uint32_t result=0;
 return p->control(p,&req,get?USB_DATA_IN:USB_NO_DATA,150,get?value:0,get?1:0,&result)==0&&result==0;
}

void efi_usb_mouse_open(struct system_table*s,struct efi_usb_mouse*m){
 struct boot_services*b=s->boot;handle*handles=0;size_t count=0;
 m->io=0;
 if(!b->fn[BS_LOCATE_HANDLES]||!b->fn[BS_HANDLE_PROTOCOL]||
    !b->fn[BS_OPEN_INFO]||!b->fn[BS_FREE_POOL])return;
 if(((locate_handles)b->fn[BS_LOCATE_HANDLES])(USB_FIND_PROTOCOL,&usb_id,0,&count,&handles)!=0||!handles)return;
 for(size_t i=0;i<count&&i<96&&!m->io;i++){
  struct usb_protocol*p=0;
  if(((get_on_handle)b->fn[BS_HANDLE_PROTOCOL])(handles[i],&usb_id,(void**)&p)!=0||
     !p||!p->control||!p->interface||!p->endpoint||!p->sync_interrupt)continue;
  uint8_t layout[9];
  if(p->interface(p,layout)!=0||layout[0]!=9||layout[1]!=4||
     layout[5]!=3||layout[6]!=1||layout[7]!=2||!unclaimed(b,handles[i]))continue;
  for(unsigned e=0;e<layout[4]&&e<4;e++){
   uint8_t ep[7];
   if(p->endpoint(p,(uint8_t)e,ep)!=0||ep[0]!=7||ep[1]!=5||
      !(ep[2]&0x80)||!(ep[2]&15)||(ep[2]&0x70)||(ep[3]&3)!=3||
      ep[5]||ep[4]<3||ep[4]>64)continue;
   uint8_t old=0xff,boot=0;
   if(!control_protocol(p,layout[2],&old,1)||old>1)break;
   if(old&&!control_protocol(p,layout[2],&boot,0))break;
   m->io=p;m->endpoint=ep[2];m->interface_number=layout[2];m->original_protocol=old;m->packet=ep[4];
   break;
  }
 }
 ((free_pool)b->fn[BS_FREE_POOL])(handles);
}

int efi_usb_mouse_poll(struct efi_usb_mouse*m,int*x,int*y,unsigned*buttons){
 struct usb_protocol*p=m->io;
 if(!p)return 0;
 uint8_t raw[64];size_t size=m->packet;uint32_t result=0;
 if(p->sync_interrupt(p,m->endpoint,raw,&size,8,&result)!=0||result||size<3||size>sizeof raw)return 0;
 *buttons=raw[0]&7;*x=(int)(int8_t)raw[1];*y=(int)(int8_t)raw[2];
 return 1;
}
void efi_usb_mouse_close(struct efi_usb_mouse*m){
 if(m->io&&m->original_protocol)control_protocol(m->io,m->interface_number,&m->original_protocol,0);
 m->io=0;
}
