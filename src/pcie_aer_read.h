#ifndef VORAMNIA_PCIE_AER_READ_H
#define VORAMNIA_PCIE_AER_READ_H
#include <stdint.h>

typedef int (*pcie_config_read32)(void *,unsigned,uint32_t *);
struct pcie_aer_status {
 uint32_t uncorrectable,correctable;
 unsigned location;
};
/* Caller must supply a proven read-only view of exactly one PCIe function.
 * No configuration changes, AER acknowledgements, or raw header logging. */
int pcie_aer_read(pcie_config_read32,void *,struct pcie_aer_status *);

enum pcie_fault_class {
 PCIE_LINK=1, PCIE_NO_COMPLETION=2, PCIE_COMPLETION_ABORT=4,
 PCIE_BAD_PACKET=8, PCIE_REQUEST=16, PCIE_INTERNAL=32, PCIE_OTHER=64
};
struct pcie_aer_delta {
 unsigned valid,classes;
};
struct pcie_aer_delta pcie_aer_difference(const struct pcie_aer_status *,
                                         const struct pcie_aer_status *);

/* Keep RX setup separate from the first transfer, and keep the endpoint
 * separate from the bridge above it. Unknown snapshots remain unknown. */
enum { PCIE_BEFORE_DMA, PCIE_BEFORE_TRANSFER, PCIE_AFTER_TRANSFER, PCIE_SAMPLE_COUNT };
struct pcie_aer_capture {
 struct pcie_aer_status phase[PCIE_SAMPLE_COUNT];
 unsigned present;
};
enum { PCIE_DMA_SETUP_INTERVAL, PCIE_TRANSFER_INTERVAL };
struct pcie_aer_delta pcie_aer_interval(const struct pcie_aer_capture *,unsigned);
/* Paired legacy endpoint status byte: bit 0 valid; bit 4 is correctable-only.
 * No observation by itself grants extraneous DMA or overrides guards. */
/* No AER baseline: callers still require legacy endpoint/route guards.
 * If a baseline exists, require same capability location, sticky
 * continuity, and no newly observed uncorrectable errors. */
int pcie_aer_setup_ok(const struct pcie_aer_status*,const struct pcie_aer_status*);
unsigned pcie_aer_fallback(unsigned extended,unsigned paired);
int pcie_prep_can_submit(unsigned paired);
#endif
