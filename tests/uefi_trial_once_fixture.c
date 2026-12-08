/* Deliberately non-returning application for the QEMU recovery gate only. */
#include "uefi.h"

status efi_main(handle image,struct system_table*s){
 (void)image;
 uint32_t a,b,c,d;
 __asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(0x40000000u),"c"(0));
 if(a<0x40000000u||b!=0x54474354u||c!=0x43544743u||d!=0x47435447u)return EFI_INVALID_PARAMETER;
 if(s->conout&&s->conout->output)
  s->conout->output(s->conout,L"RECOVERY FIXTURE: TEST ENTERED; WAITING FOR HARD RESET\r\n");
 for(;;)__asm__ volatile("pause");
}
