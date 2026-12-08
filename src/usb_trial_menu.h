#ifndef VORAMNIA_USB_TRIAL_MENU_H
#define VORAMNIA_USB_TRIAL_MENU_H
#include "uefi.h"

/* Run using firmware interfaces before acquiring the final EFI memory map.
 * Return 0 to stop and return control to firmware; 1 to boot the guest. */
int usb_trial_menu(struct system_table *,unsigned *,unsigned *);
#ifdef VORAMNIA_RELAY_LAB
int usb_trial_lab_confirm(struct system_table *);
#endif
#endif
