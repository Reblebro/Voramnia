#ifndef VORAMNIA_IWL8265_FW_H
#define VORAMNIA_IWL8265_FW_H
#include <stddef.h>
#include <stdint.h>
#include "pci.h"
enum { IWL8265_API=36, IWL8265_LIMIT=4*1024*1024, IWL8265_MAX_SECTIONS=32 };
enum iwl8265_phase { IWL8265_INIT=0, IWL8265_RUNTIME=1 };
enum iwl8265_region { IWL8265_CPU1=0, IWL8265_CPU2=1, IWL8265_PAGING=2 };
struct iwl8265_span { uint32_t raw_destination, offset, length; uint8_t phase, region; };
struct iwl8265_image {
    unsigned api, cpus, used;
    struct iwl8265_span span[IWL8265_MAX_SECTIONS];
};
/* Non-mutating preflight. Raw offsets are not addresses the kernel may use.
 * It does not attest firmware provenance, configure PCI, or start the device. */
const struct pci_device *iwl8265_identify(const struct pci_inventory *);
int iwl8265_parse(const void *,size_t,struct iwl8265_image *);
#endif
