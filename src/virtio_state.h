#ifndef VORAMNIA_VIRTIO_STATE_H
#define VORAMNIA_VIRTIO_STATE_H
#include "state.h"
#include "pci.h"
/* Experimental QEMU-only legacy virtio transport, enabled explicitly at build. */
int virtio_state_init(const struct pci_inventory*,pci_read,void*,struct state_io*);
#endif
