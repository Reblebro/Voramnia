#ifndef VORAMNIA_UEFI_DESKTOP_H
#define VORAMNIA_UEFI_DESKTOP_H
#include "uefi.h"
#include "desktop.h"
enum efi_desktop_key { EFI_DESK_IGNORED, EFI_DESK_APPLIED, EFI_DESK_NATIVE };
enum efi_desktop_key efi_desktop_apply_key(struct desktop*,uint16_t,uint16_t);
int efi_pointer_pixel(uint64_t,uint64_t,uint64_t,int,int*);
/* Track each firmware absolute channel separately. A stationary first touch
 * is evidence of contact, not evidence that this channel supplies position. */
struct efi_absolute_track { int x, y; unsigned contact, moving; };
enum { EFI_ABS_MOVE=1, EFI_ABS_PRESS=2, EFI_ABS_RELEASE=4 };
unsigned efi_absolute_sample(struct efi_absolute_track*,int,int,unsigned);
#ifdef VORAMNIA_FIRMWARE_DESKTOP
/* Returns to native boot upon F8 followed by N. No disk or network I/O in this mode. */
void efi_input_desktop(handle,struct system_table*,const struct boot_info*);
#endif
#endif
