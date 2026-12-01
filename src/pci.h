#ifndef VORAMNIA_PCI_H
#define VORAMNIA_PCI_H
#include <stdint.h>
#define PCI_MAX 256
struct pci_device {uint8_t bus,slot,func,baseclass,subclass,prog_if;uint16_t vendor,device;};
struct pci_inventory {struct pci_device devices[PCI_MAX];unsigned count,total,buses;};
typedef uint32_t (*pci_read)(void*,uint8_t,uint8_t,uint8_t,uint8_t);
void pci_scan(struct pci_inventory*,pci_read,void*);
#endif
