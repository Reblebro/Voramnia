#ifndef VORAMNIA_IWL8265_ROUTE_H
#define VORAMNIA_IWL8265_ROUTE_H
#include "pcie_ecam.h"
typedef int (*pcie_change_command)(void*,const struct pcie_target*,uint16_t,uint16_t);
struct iwl8265_route_io {void*ctx;pci_read read;pcie_change_command change;};
enum iwl8265_route_result {
 IWL_ROUTE_NONE,IWL_ROUTE_ALREADY_OPEN,IWL_ROUTE_OPENED,
 IWL_ROUTE_REFUSED,IWL_ROUTE_CHANGED,IWL_ROUTE_RESTORE_UNCERTAIN
};
/* Stable diagnostic values for Lab 35; NONE means the inspection passed. */
enum iwl8265_route_detail {
 IWL_ROUTE_DETAIL_NONE,IWL_ROUTE_TOPOLOGY,IWL_ROUTE_ROOT_ID,IWL_ROUTE_READ,
 IWL_ROUTE_MEM_OFF,IWL_ROUTE_ENDPOINT_ON,IWL_ROUTE_IDENTITY,
 IWL_ROUTE_BAD_CAPS,IWL_ROUTE_POWER_STATE,IWL_ROUTE_MSI,IWL_ROUTE_MSIX,
 IWL_ROUTE_SLOT,IWL_ROUTE_ROOT_EVENTS,IWL_ROUTE_LINK,
 IWL_ROUTE_INTX,IWL_ROUTE_BUS_RANGE,IWL_ROUTE_SIBLING,IWL_ROUTE_NO_PM,
 IWL_ROUTE_SLOT_HOTPLUG,IWL_ROUTE_SLOT_HARDWARE,IWL_ROUTE_SLOT_CONTROLS,IWL_ROUTE_SLOT_STATUS,
 IWL_ROUTE_IRQ_PENDING,IWL_ROUTE_ENDPOINT_IRQ,IWL_ROUTE_IRQ_POLICY
};
struct iwl8265_route {
 const struct iwl8265_route_io *io;
 struct pcie_target endpoint,root;
 uint32_t buses;
 uint16_t original,active;
 uint8_t exp,attempted,owned,closed;
#ifdef VORAMNIA_8265_FIXED_SLOT_LAB
 uint8_t fixed_slot;
 uint32_t slot_cap,slot_state;
#endif
#ifdef VORAMNIA_8265_BRIDGE_IRQ_LAB
 uint16_t masked;
 uint8_t irq_required,irq_attempted,pin,pm,msi,msix;
#endif
 enum iwl8265_route_result result;
 enum iwl8265_route_detail detail;
};
/* No shared-bus grants, policy changes, error acknowledgements or resets.
 * Only exact Command.BME and the opt-in fixed-slot IRQ mask can be leased
 * on a verified single-device root port. Keep endpoint BME off at open. */
/* Inspect exactly the same conditions as open, without a Command write. */
enum iwl8265_route_detail iwl8265_route_inspect(const struct iwl8265_route_io*,
                        const struct pci_inventory*,const struct pcie_target*);
int iwl8265_route_open(struct iwl8265_route*,const struct iwl8265_route_io*,
                        const struct pci_inventory*,const struct pcie_target*);
int iwl8265_route_ready(struct iwl8265_route*);
int iwl8265_route_close(struct iwl8265_route*,int endpoint_quiet);
#endif
