#ifndef VORAMNIA_USB_TRIAL_MENU_H
#define VORAMNIA_USB_TRIAL_MENU_H
#include "uefi.h"

enum trial_boot { TRIAL_BOOT_CANCEL, TRIAL_BOOT_AUTO, TRIAL_BOOT_NATIVE, TRIAL_BOOT_FIRMWARE, TRIAL_BOOT_NET_UPDATE };
/* Run using firmware interfaces before acquiring the final EFI memory map.
 * Return a trial_boot choice. */
int usb_trial_menu(handle, struct system_table *,unsigned *,unsigned *);
#ifdef VORAMNIA_RELAY_LAB
int usb_trial_lab_confirm(struct system_table *);
#endif
#endif
