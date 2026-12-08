#include "uefi_desktop.h"
#include "iwl8265_probe.h"
#include <assert.h>
#include <stdio.h>
static int fake_register(void*ctx,uint32_t off,uint32_t*v){
 unsigned*n=ctx;
 ++*n;
 if(off==IWL8265_CSR_REV){*v=0x230;return 1;}
 if(off==IWL8265_CSR_GP){*v=0;return 1;}
 return 0;
}
int main(void){
 struct desktop d;
 desktop_init(&d,640,480);
 assert(efi_desktop_apply_key(&d,0,'\t')==EFI_DESK_APPLIED&&d.selected==1);
 int old=d.icons[1].x;
 assert(efi_desktop_apply_key(&d,3,0)==EFI_DESK_APPLIED&&d.icons[1].x==old+1);
 assert(efi_desktop_apply_key(&d,13,0)==EFI_DESK_APPLIED&&d.settings_open);
 assert(efi_desktop_apply_key(&d,15,0)==EFI_DESK_APPLIED&&d.notes_open&&!d.settings_open);
 assert(efi_desktop_apply_key(&d,0,'z')==EFI_DESK_APPLIED&&d.note.text[0]=='z');
 assert(efi_desktop_apply_key(&d,0,'\r')==EFI_DESK_APPLIED&&d.note.text[1]=='\n');
 assert(efi_desktop_apply_key(&d,0,39)==EFI_DESK_APPLIED&&d.note.text[2]==39);
 assert(efi_desktop_apply_key(&d,0,0x2019)==EFI_DESK_APPLIED&&d.note.text[3]==39);
 assert(efi_desktop_apply_key(&d,0,0x2022)==EFI_DESK_IGNORED);
 assert(!d.notes_storage);
 assert(efi_desktop_apply_key(&d,18,0)==EFI_DESK_NATIVE);
 assert(efi_desktop_apply_key(&d,23,0)==EFI_DESK_APPLIED&&!d.notes_open);
 int x=-1;
 assert(efi_pointer_pixel(50,10,90,641,&x)&&x==320);
 assert(efi_pointer_pixel(UINT64_MAX,10,90,641,&x)&&x==640);
 assert(efi_pointer_pixel(0,10,90,641,&x)&&x==0);
 assert(!efi_pointer_pixel(0,0,UINT64_MAX,641,&x));
 assert(!efi_pointer_pixel(0,0,0,641,&x));
 unsigned reads=0;uint32_t rev=99,gp=99;
 assert(!iwl8265_registers(0,fake_register,&reads,&rev,&gp)&&reads==0&&rev==0&&gp==0);
 assert(iwl8265_registers(2,fake_register,&reads,&rev,&gp)&&reads==2&&rev==0x230&&gp==0);
 puts("PASS: firmware key routing, read-only Notes, native handoff, bounded absolute axes");
 return 0;
}
