/* Standalone QEMU/OVMF fixture with a synthetic device. Do not install. */
#ifndef VORAMNIA_TEST_IWL8265_HANDOFF
#error This program is only for the isolated handoff fixture
#endif
#include "iwl8265_probe.h"
#include "uefi_pci_io.h"

typedef status (*install_fn)(handle*,const struct guid*,unsigned,void*);
typedef status (*open_fn)(handle,const struct guid*,void**,handle,handle,uint32_t);
typedef status (*close_fn)(handle,const struct guid*,handle,handle);
static const struct guid pci_guid={0x4cf5b200,0x68b8,0x4ca5,{0x9e,0xec,0xb2,0x3e,0x3f,0x50,0x02,0x9a}};
static const struct guid path_guid={0x09576e91,0x6d3f,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid binding_guid={0x18a031ab,0xb443,0x4d1a,{0xa5,0xc0,0x0c,0x09,0x26,0x1e,0x9f,0x71}};
static const uint8_t fixture_path[]={1,4,20,0,0xc5,0x2d,0x97,0x5f,0xf1,0xb4,0x3c,0x4e,
                                    0xa4,0x4d,0xc8,0x40,0x09,0xa4,0xa1,0x81,0x7f,0xff,4,0};
static handle fake_card,fake_owner;
static close_fn close_protocol;
static unsigned stops;
static uint16_t command;

static status fake_cfg(struct pci_io*p,unsigned width,uint32_t offset,size_t n,void*out){
 (void)p;
 if(n!=1)return 1;
 if(width==2&&offset==0){*(uint32_t*)out=IWL8265_PCI_ID;return 0;}
 if(width==2&&offset==8){*(uint32_t*)out=IWL8265_PCI_NETWORK_OTHER<<8;return 0;}
 if(width==1&&offset==4){*(uint16_t*)out=command;return 0;}
 return 1;
}
static struct pci_io fake_pci={.cfg_read=fake_cfg};
static status stop(struct iwl_efi_driver_binding*b,handle c,size_t n,handle*children){
 (void)children;
 if(b->binding!=fake_owner||c!=fake_card||n)return 1;
 stops++;
 return close_protocol(fake_card,&pci_guid,fake_owner,fake_card);
}
static struct iwl_efi_driver_binding fake_binding={.stop=stop,.version=0x10};
static void finish(uint8_t result){
 /* QEMU-only I/O channels; the production EFI images do not link this file. */
 __asm__ volatile("outb %0,%1"::"a"(result),"Nd"((uint16_t)0xf4));
}
status efi_main(handle image,struct system_table*s){
 struct boot_services*b=s->boot;
 install_fn install=(install_fn)b->fn[13];
 open_fn open_protocol=(open_fn)b->fn[32];
 close_protocol=(close_fn)b->fn[33];
 void*iface=0;
 if(install(&fake_card,&path_guid,0,(void*)fixture_path)!=0||
    install(&fake_card,&pci_guid,0,&fake_pci)!=0||
    install(&fake_owner,&binding_guid,0,&fake_binding)!=0){finish(2);return 1;}
 fake_binding.binding=fake_binding.image=fake_owner;
 if(open_protocol(fake_card,&pci_guid,&iface,fake_owner,fake_card,0x10)!=0||iface!=&fake_pci){
  finish(3);return 1;
 }
 struct iwl8265_stop_plan plan;
 if(!efi_iwl8265_stop_plan(image,s,&plan)||plan.device!=fake_card||plan.driver!=fake_owner||stops){
  finish(4);return 1;
 }
 command=4;
 if(efi_iwl8265_stop_confirm(image,s,&plan,1)!=IWL_STOP_DECLINED||stops){finish(5);return 1;}
 command=0;
 if(!efi_iwl8265_stop_plan(image,s,&plan)||
    efi_iwl8265_stop_confirm(image,s,&plan,1)!=IWL_STOP_RELEASED||stops!=1||plan.driver){
  finish(6);return 1;
 }
 if(efi_iwl8265_stop_confirm(image,s,&plan,1)!=IWL_STOP_DECLINED||stops!=1){finish(7);return 1;}
 finish(0x10);
 return 0;
}
