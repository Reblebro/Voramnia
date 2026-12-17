#include "uefi.h"
#ifdef VORAMNIA_USB_TRIAL
#include "usb_trial_menu.h"
#endif
#ifdef VORAMNIA_FIRMWARE_DESKTOP
#include "uefi_desktop.h"
#endif
#ifdef VORAMNIA_RELAY_LAB
#include "uefi_relay_lab.h"
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
#include "uefi_8265_firmware.h"
#include "iwl8265_upload.h"
static _Alignas(4096) unsigned char wlan_firmware[IWL8265_FIRMWARE_BYTES];
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "uefi_signed_update.h"
#include "update_snapshot.h"
static struct update_snapshot update_snapshot;
#endif
static struct boot_info info;
static _Alignas(16) unsigned char memory_map[262144];
static struct guid gop_id={0x9042a9de,0x23dc,0x4a38,{0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static void message(struct system_table*s,const uint16_t*t){if(s->conout)s->conout->output(s->conout,t);}
struct config_entry {struct guid id;void* table;};
static int guid_eq(const struct guid*a,const struct guid*b){const unsigned char*x=(const unsigned char*)a,*y=(const unsigned char*)b;for(unsigned n=0;n<16;n++)if(x[n]!=y[n])return 0;return 1;}
static uint64_t rsdp(struct system_table*s){static const struct guid v2={0x8868e871,0xe4f1,0x11d3,{0xbc,0x22,0x00,0x80,0xc7,0x3c,0x88,0x81}},v1={0xeb9d2d30,0x2d88,0x11d3,{0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d}};struct config_entry*t=s->config;uint64_t old=0;if(!t||s->entries>4096)return 0;for(size_t n=0;n<s->entries;n++){if(guid_eq(&t[n].id,&v2))return (uintptr_t)t[n].table;if(guid_eq(&t[n].id,&v1))old=(uintptr_t)t[n].table;}return old;}
static const unsigned char* resolve(void*ctx,uint64_t a,size_t n){const struct boot_info*b=ctx;if(!a||!n||n>UINT64_MAX-a||b->descriptor_size<40||b->map_size%b->descriptor_size)return 0;const unsigned char*p=b->memory_map;for(size_t j=0;j<b->map_size;j+=b->descriptor_size){const unsigned char*d=p+j;uint32_t type=0;uint64_t base=0,pages=0;for(unsigned k=0;k<4;k++)type|=(uint32_t)d[k]<<(8*k);for(unsigned k=0;k<8;k++){base|=(uint64_t)d[8+k]<<(8*k);pages|=(uint64_t)d[24+k]<<(8*k);}if(type!=9&&type!=10&&type!=4&&type!=6&&type!=2)continue;if(pages>(UINT64_MAX-base)/4096)continue;if(a>=base&&a+n<=base+pages*4096)return (const unsigned char*)(uintptr_t)a;}return 0;}
static int mask_ok(uint32_t m){if(!m)return 0;while(!(m&1))m>>=1;while(m&1)m>>=1;return m==0;}
status efi_main(handle image,struct system_table*s){
#if defined(VORAMNIA_USB_TRIAL) && (!defined(VORAMNIA_NATIVE_8265_TRIAL) || defined(VORAMNIA_8265_PERSIST_UPDATE_LAB))
 int choice=usb_trial_menu(image,s,&info.firmware_keyboard,&info.firmware_pointer);
 if (!choice) return 0x8000000000000015ULL; /* EFI_ABORTED */
#endif
#if defined(VORAMNIA_NATIVE_8265_TRIAL) && !defined(VORAMNIA_8265_PERSIST_UPDATE_LAB)
 message(s,L"Native 8265 test selected. Power off for the normal desktop.\r\n");
#endif
 struct boot_services*b=s->boot; struct gop*g=0; status r=((locate_fn)b->fn[37])(&gop_id,0,(void**)&g);
 if(EFI_ERROR(r)||!g||!g->mode||!g->mode->info){message(s,L"Voramnia: GOP unavailable.\r\n");return EFI_ERROR(r)?r:EFI_INVALID_PARAMETER;}
 struct gop_mode*m=g->mode;struct mode_info*v=m->info;
 if(!m->base||v->width<640||v->height<480||v->stride<v->width||v->format>2||(uint64_t)v->stride*v->height*4>m->size||v->width>16384||v->height>16384){message(s,L"Voramnia: unsupported framebuffer.\r\n");return EFI_INVALID_PARAMETER;}
 if(v->format==2&&(!mask_ok(v->red)||!mask_ok(v->green)||!mask_ok(v->blue)||(v->red&v->green)||(v->red&v->blue)||(v->green&v->blue))){message(s,L"Voramnia: unsupported pixel masks.\r\n");return EFI_INVALID_PARAMETER;}
 info.framebuffer=m->base;info.framebuffer_size=m->size;info.width=v->width;info.height=v->height;info.stride=v->stride;info.format=v->format;info.red=v->red;info.green=v->green;info.blue=v->blue;
 uint64_t acpi_addr=rsdp(s);
 ((watchdog_fn)b->fn[29])(0,0,0,0);
#ifdef VORAMNIA_NATIVE_8265_LAB
 /* Only immutable PCI values, captured before fetching the final map key. */
 efi_iwl_native_seed(s,&info.wlan);
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
 if(efi_8265_firmware(image,s,wlan_firmware,sizeof wlan_firmware)&&
    iwl8265_firmware_matches(wlan_firmware,sizeof wlan_firmware))
  info.wlan_firmware=wlan_firmware;
 message(s,info.wlan_firmware?L"8265 firmware verified from this USB.\r\n":
                            L"8265 firmware missing or hash failed on this USB.\r\n");
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 if(efi_update_snapshot(image,s,&update_snapshot))info.update_snapshot=&update_snapshot;
 message(s,info.update_snapshot?L"Signed update state snapshotted for native fetch.\r\n":
                            L"Signed update state unavailable; native fetch can verify only.\r\n");
 (void)efi_update_url_load(image,s,info.update_url,sizeof info.update_url,&info.update_url_status);
#endif
#ifdef VORAMNIA_RELAY_LAB
 int lab_done=0;
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
 int net_done=0;
#endif
 for(int attempt=0;attempt<4;attempt++){
  size_t len=sizeof(memory_map),key=0,ds=0;uint32_t ver=0;
  r=((map_fn)b->fn[4])(&len,memory_map,&key,&ds,&ver);
  if(EFI_ERROR(r)){if(attempt==0)message(s,L"Voramnia: memory map unavailable.\r\n");return r;}
  if(len>sizeof(memory_map)||ds<40||!len||len%ds||ver!=1)return EFI_INVALID_PARAMETER;
  info.memory_map=memory_map;info.map_size=len;info.descriptor_size=ds;info.descriptor_version=ver;
  acpi_probe(&info.acpi,acpi_addr,resolve,&info);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
  if(choice==TRIAL_BOOT_FIRMWARE||
     (choice==TRIAL_BOOT_AUTO&&info.acpi.fadt_valid&&!info.acpi.has_8042&&info.firmware_keyboard)){
   choice=TRIAL_BOOT_NATIVE;
   efi_input_desktop(image,s,&info);
   /* Firmware UI activity may change the memory map. Read it again. */
   continue;
  }
#endif
#ifdef VORAMNIA_RELAY_LAB
  if(!lab_done){
   lab_done=1;uefi_relay_lab(image,s,&info);
   /* Network activity invalidates the old memory-map key. */
   continue;
  }
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
  if(choice==TRIAL_BOOT_NET_UPDATE && !net_done){
   net_done=1;
   if(efi_network_update_screen(image,s,&info)){
    message(s,L"ACTIVE BOOT FILE CHANGED. POWER OFF TO BOOT IT.\r\n");
    return 0x8000000000000015ULL; /* EFI_ABORTED */
   }
   /* UEFI file and firmware activity may change the memory map. */
   continue;
  }
#endif
  r=((exit_fn)b->fn[26])(image,key);
  if(!EFI_ERROR(r)){__asm__ volatile("cli" ::: "memory");kernel_enter(&info);}
  if(r!=EFI_INVALID_PARAMETER)return r;
 }
 return r;
}
