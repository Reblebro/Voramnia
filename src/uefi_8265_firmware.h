#ifndef VORAMNIA_UEFI_8265_FIRMWARE_H
#define VORAMNIA_UEFI_8265_FIRMWARE_H
#include "uefi.h"
enum { IWL8265_FIRMWARE_BYTES=2432528 };
/* Open a file read-only on the booting USB's own device. Never enumerate or
 * read other media; hash/authentication occurs before any NIC activity. */
int efi_8265_firmware(handle,struct system_table*,void*,size_t);
#endif
