#ifndef VORAMNIA_PCIE_ECAM_H
#define VORAMNIA_PCIE_ECAM_H
#include "pci.h"
#include "vm.h"
enum { PCIE_MCFG_MAX=16 };
struct pcie_mcfg_window {uint64_t base;uint16_t segment;uint8_t first,last;};
struct pcie_mcfg {struct pcie_mcfg_window windows[PCIE_MCFG_MAX];unsigned count;};
struct pcie_target {uint32_t id,classrev;uint8_t bus,slot,function;};
struct pcie_ecam_view {const struct vm *vm;uint64_t page;struct pcie_target device;};

int pcie_mcfg_parse(struct pcie_mcfg*,const void*,size_t);
int pcie_mcfg_page(const struct pcie_mcfg*,const struct pcie_target*,uint64_t*);
int pcie_upstream(const struct pci_inventory*,unsigned,pci_read,void*,struct pcie_target*);
int pcie_ecam_map(struct pcie_ecam_view*,struct vm*,const struct pcie_mcfg*,
                   const struct pcie_target*,const void*,size_t,size_t);
int pcie_ecam_read32(void*,unsigned,uint32_t*);
int pcie_ecam_identity(const struct pcie_ecam_view*);
#endif
