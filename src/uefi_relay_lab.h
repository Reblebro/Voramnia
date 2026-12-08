#ifndef VORAMNIA_UEFI_RELAY_LAB_H
#define VORAMNIA_UEFI_RELAY_LAB_H
#include "uefi.h"
/* VM-only wrapped HTTP transport, before ExitBootServices. */
void uefi_relay_lab(struct system_table*, const struct boot_info*);
#endif
