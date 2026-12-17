#ifndef VORAMNIA_UEFI_SIGNED_UPDATE_H
#define VORAMNIA_UEFI_SIGNED_UPDATE_H
#include "uefi.h"

#ifdef VORAMNIA_SIGNED_USB_UPDATE
/* Local owner action on the currently booted USB volume. Uses only existing
 * VORAUSB1 packages and the existing VORAMNIA trial layout. */
void efi_signed_update_screen(handle image,struct system_table*s);
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
struct update_snapshot;
/* Read-only snapshot of the USB update state before ExitBootServices. */
int efi_update_snapshot(handle image,struct system_table*s,struct update_snapshot*out);
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
/* Manual pre-ExitBootServices Wi-Fi fetch, persistent USB stage, apply and
 * factory restore. Returns 1 when the active boot file changed. */
int efi_network_update_screen(handle image,struct system_table*s,struct boot_info*b);
#endif
#endif
