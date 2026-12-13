#ifndef VORA_NVME_FILES_H
#define VORA_NVME_FILES_H
#include "files.h"
#include "pci.h"
#include "vm.h"
/* Lab-only native NVMe backend. Explicit QEMU controller/namespace identity.
 * No physical controller is eligible. The volume must already be formatted. */
int nvme_files_init(const struct pci_inventory*,pci_read,void*,struct vm*,vf_io*);
#endif
