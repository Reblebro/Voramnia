#ifndef VORA_EFI_FILES_H
#define VORA_EFI_FILES_H
#include "uefi.h"
#include "files.h"
/* Explicit boot-volume container only. No enumeration or raw disk writes. */
struct efi_file;
typedef struct {struct efi_file*file;unsigned fault;} efi_files;
int efi_files_open(efi_files*,handle,struct system_table*,vf_io*);
int efi_files_close(efi_files*);
#endif
