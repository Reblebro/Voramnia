#include "uefi.h"
#include "update_manifest.h"
#include "trial_once_images.h"

/* This is a standalone offline USB chooser: no disk, network, or NVRAM API. */
enum { BS_FREE_POOL=6, BS_CREATE=7, BS_TIMER=8, BS_WAIT=9, BS_CLOSE=11,
       BS_LOAD=22, BS_START=23, BS_UNLOAD=25, BS_STALL=28 };
enum { SCAN_ESC=0x17, TIMER_RELATIVE=2 };
struct input_key {uint16_t scan,unicode;};
struct text_in {void*reset;status (*read)(struct text_in*,struct input_key*);handle wait;};
typedef status (*create_fn)(uint32_t,size_t,void*,void*,handle*);
typedef status (*timer_fn)(handle,uint32_t,uint64_t);
typedef status (*wait_fn)(size_t,handle*,size_t*);
typedef status (*load_fn)(uint8_t,handle,void*,void*,size_t,handle*);
typedef status (*start_fn)(handle,size_t*,uint16_t**);
typedef status (*handle_fn)(handle);
typedef status (*release_fn)(void*);
typedef status (*stall_fn)(size_t);
#define EFI_ABORTED 0x8000000000000015ULL

static void say(struct system_table*s,const uint16_t*msg){
 if(s->conout&&s->conout->output)s->conout->output(s->conout,msg);
}

static int decide(struct system_table*s,uint16_t positive,unsigned seconds){
 struct text_in*in=s->conin;struct boot_services*b=s->boot;
 if(!s->conout||!s->conout->output||!in||!in->read||!in->wait||
    !b->fn[BS_CREATE]||!b->fn[BS_TIMER]||!b->fn[BS_WAIT]||!b->fn[BS_CLOSE])return 0;
 handle timeout=0;
 status created=((create_fn)b->fn[BS_CREATE])(0x80000000u,0,0,0,&timeout);
 if(created||!timeout)return 0;
 int yes=0;
 if(((timer_fn)b->fn[BS_TIMER])(timeout,TIMER_RELATIVE,seconds*10000000ull)==0){
  handle events[2]={timeout,in->wait};
  for(unsigned i=0;i<128;i++){
   size_t index=0;
   if(((wait_fn)b->fn[BS_WAIT])(2,events,&index)!=0||index!=1)break;
   struct input_key key={0,0};
   if(in->read(in,&key)!=0)continue;
   if(key.scan==SCAN_ESC||key.unicode=='\r'||key.unicode=='n'||key.unicode=='N')break;
   if(!key.scan&&(key.unicode==positive||key.unicode==positive+('a'-'A'))){yes=1;break;}
  }
 }
 if(((handle_fn)b->fn[BS_CLOSE])(timeout)!=0)return 0;
 return yes;
}

static handle load(handle parent,struct system_table*s,const unsigned char*data,size_t size,
                   const unsigned char expected[32]){
 unsigned char actual[32];
 update_sha256(data,size,actual);
 for(size_t i=0;i<sizeof actual;i++)if(actual[i]!=expected[i])return 0;
 struct boot_services*b=s->boot;handle next=0;
 /* Buffer is embedded in the signed chooser; no arbitrary file can be loaded.
  * Firmware still applies its own image policy. Do not override a refusal. */
 if(((load_fn)b->fn[BS_LOAD])(0,parent,0,(void*)data,size,&next)!=0){
  if(next&&b->fn[BS_UNLOAD])((handle_fn)b->fn[BS_UNLOAD])(next);
  return 0;
 }
 return next;
}

static status start(struct system_table*s,handle child){
 size_t size=0;uint16_t*exit_message=0;
 status r=((start_fn)s->boot->fn[BS_START])(child,&size,&exit_message);
 if(exit_message&&s->boot->fn[BS_FREE_POOL])
  ((release_fn)s->boot->fn[BS_FREE_POOL])(exit_message);
 return r;
}

status efi_main(handle image,struct system_table*s){
 if(!image||!s||!s->boot||!s->boot->fn[BS_LOAD]||!s->boot->fn[BS_START])
  return EFI_INVALID_PARAMETER;
 say(s,L"\r\nVORAMNIA USB RECOVERY MENU\r\n");
 say(s,L"Trial 10 starts by default in 6 seconds. ENTER starts it now.\r\n");
 say(s,L"T: select Wi-Fi test for this boot only\r\n");
 if(decide(s,'T',6)){
  say(s,L"WIFI TEST CONFIRMATION: Y starts the test once. ESC keeps Trial 10.\r\n");
  if(decide(s,'Y',8)){
   handle test=load(image,s,test_image,sizeof test_image,test_sha);
   if(test){
    say(s,L"STARTING WIFI TEST FOR ONE BOOT\r\n");
    (void)start(s,test);
    /* StartImage may have changed volatile device state. Never launch the
     * stable desktop in that same boot, even if the status was success. */
    say(s,L"WIFI TEST RETURNED. POWER OFF AND BOOT AGAIN FOR TRIAL 10.\r\n");
    for(;;){
     if(s->boot->fn[BS_STALL])((stall_fn)s->boot->fn[BS_STALL])(100000);
     else __asm__ volatile("pause");
    }
   }
   say(s,L"WIFI TEST IMAGE REJECTED; NOT RUN.\r\n");
  }
 }
 handle stable=load(image,s,stable_image,sizeof stable_image,stable_sha);
 if(!stable){
  say(s,L"TRIAL 10 COULD NOT START. BOOT WITHOUT THE USB AND RESTORE TRIAL 10.\r\n");
  return EFI_ABORTED;
 }
 say(s,L"STARTING KNOWN-GOOD TRIAL 10\r\n");
 return start(s,stable);
}
