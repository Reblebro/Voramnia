#ifndef VORAMNIA_IWL8265_ROUTE_H
#define VORAMNIA_IWL8265_ROUTE_H
#include "pcie_ecam.h"
typedef int (*pcie_change_command)(void*,const struct pcie_target*,uint16_t,uint16_t);
struct iwl8265_route_io {void*ctx;pci_read read;pcie_change_command change;};
enum iwl8265_route_result {
 IWL_ROUTE_NONE,IWL_ROUTE_ALREADY_OPEN,IWL_ROUTE_OPENED,
 IWL_ROUTE_REFUSED,IWL_ROUTE_CHANGED,IWL_ROUTE_RESTORE_UNCERTAIN
};
struct iwl8265_route {
 const struct iwl8265_route_io *io;
 struct pcie_target endpoint,root;
 uint32_t buses;
 uint16_t original,active;
 uint8_t exp,attempted,owned,closed;
 enum iwl8265_route_result result;
};
/* No shared-bus grants, policy changes, error acknowledgements or resets.
 * Only the exact Command.BME bit may be temporarily enabled on a verified
 * single-device Intel root port. Caller must keep the endpoint off at open. */
int iwl8265_route_open(struct iwl8265_route*,const struct iwl8265_route_io*,
                        const struct pci_inventory*,const struct pcie_target*);
int iwl8265_route_ready(struct iwl8265_route*);
int iwl8265_route_close(struct iwl8265_route*);
#endif
