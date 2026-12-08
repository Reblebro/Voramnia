#ifndef VORAMNIA_UEFI_PCI_IO_H
#define VORAMNIA_UEFI_PCI_IO_H
#include "uefi.h"
struct pci_io {
 void*poll_mem,*poll_io;
 status (*mem_read)(struct pci_io*,unsigned,uint8_t,uint64_t,size_t,void*);
 status (*mem_write)(struct pci_io*,unsigned,uint8_t,uint64_t,size_t,void*);
 void*io_read,*io_write;
 status (*cfg_read)(struct pci_io*,unsigned,uint32_t,size_t,void*);
 void*cfg_write,*copy_mem;
 status (*map)(struct pci_io*,unsigned,void*,size_t*,uint64_t*,void**);
 status (*unmap)(struct pci_io*,void*);
 status (*alloc_buffer)(struct pci_io*,unsigned,unsigned,size_t,void**,uint64_t);
 status (*free_buffer)(struct pci_io*,size_t,void*);
 void*flush,*location;
 status (*attributes)(struct pci_io*,unsigned,uint64_t,uint64_t*);
 status (*bar_attributes)(struct pci_io*,uint8_t,uint64_t*,void**);
};
_Static_assert(offsetof(struct pci_io,cfg_read)==48,"UEFI PCI I/O ABI");
_Static_assert(offsetof(struct pci_io,map)==72,"UEFI PCI I/O Map ABI");
_Static_assert(offsetof(struct pci_io,alloc_buffer)==88,"UEFI PCI I/O AllocateBuffer ABI");
_Static_assert(offsetof(struct pci_io,attributes)==120,"UEFI PCI I/O Attributes ABI");
_Static_assert(offsetof(struct pci_io,bar_attributes)==128,"UEFI PCI I/O BAR ABI");
#endif
