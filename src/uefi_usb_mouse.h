#ifndef VORAMNIA_UEFI_USB_MOUSE_H
#define VORAMNIA_UEFI_USB_MOUSE_H
#include "uefi.h"
struct efi_usb_mouse {
 void*io;
 uint8_t endpoint,interface_number,original_protocol,packet;
};
void efi_usb_mouse_open(struct system_table*,struct efi_usb_mouse*);
void efi_usb_mouse_close(struct efi_usb_mouse*);
int efi_usb_mouse_poll(struct efi_usb_mouse*,int*,int*,unsigned*);
#endif
