#ifndef VORAMNIA_IWL8265_MODEL_H
#define VORAMNIA_IWL8265_MODEL_H
#include <stddef.h>
#include <stdint.h>
#include "iwl8265_rx.h"
#include "iwl8265_link.h"
#include "iwl8265_cmd_bus.h"

/* Reusable host-side software model of the Intel 8265 legacy register and
 * DMA contract. It is test-only: no production source includes this file.
 * The model checks register order, ownership, bus mastering, descriptors,
 * and DMA addresses, then returns deterministic synthetic firmware data.
 * It does not prove anything about a physical ThinkPad. */
enum {
 IWL8265_MODEL_BAR_BYTES=8192,
 IWL8265_MODEL_CONFIG_BYTES=256,
 IWL8265_MODEL_PCI_BUS=2,
 IWL8265_MODEL_PCI_SLOT=3,
 IWL8265_MODEL_PCI_FUNC=0,
 IWL8265_MODEL_BAR_BASE=0xd0000000u,
 IWL8265_MODEL_SCD_SRAM=0x804000u,
 IWL8265_MODEL_MAX_DMA=8,
 IWL8265_MODEL_MAX_LOG=512,
 IWL8265_MODEL_MAX_TX=96,
 IWL8265_MODEL_TX_DATA=256,
 IWL8265_MODEL_SRAM_BYTES=0x100000u
};
enum iwl8265_model_dma_kind {
 IWL8265_MODEL_DMA_RX=1, IWL8265_MODEL_DMA_TX, IWL8265_MODEL_DMA_STAGE, IWL8265_MODEL_DMA_BC
};
enum iwl8265_model_fault {
 IWL8265_MODEL_FAULT_NONE=0,
 IWL8265_MODEL_FAULT_DMA_WITHOUT_BME=1u<<0,
 IWL8265_MODEL_FAULT_RX_POINTER_ORDER=1u<<1,
 IWL8265_MODEL_FAULT_BAD_DESCRIPTOR=1u<<2,
 IWL8265_MODEL_FAULT_BAD_REGISTER=1u<<3,
 IWL8265_MODEL_FAULT_RX_PAGE=1u<<4,
 IWL8265_MODEL_FAULT_STUCK=1u<<5
};
struct iwl8265_model_dma {
 void *host;
 uint64_t bus;
 size_t bytes;
 enum iwl8265_model_dma_kind kind;
};
struct iwl8265_model_write {
 uint32_t reg,value;
};
struct iwl8265_model_tx {
 uint32_t kick;
 unsigned queue,slot,length;
 uint64_t ring_bus,tfd_bus,data_bus;
 uint8_t data[IWL8265_MODEL_TX_DATA];
};
struct iwl8265_model {
 /* PCI configuration space and the exact owner command word. */
 uint32_t cfg[IWL8265_MODEL_CONFIG_BYTES/4];
 uint16_t pci_command,pci_initial;
 unsigned pci_changes,bme_enables,pci_contained;
 /* BAR0 register image plus legacy indirect windows. */
 uint32_t regs[IWL8265_MODEL_BAR_BYTES/4];
 uint32_t prph[0x400/4];
 uint32_t lmpm_chick,release_cpu;
 uint32_t prph_sel_wr,prph_sel_rd;
 uint8_t sram[IWL8265_MODEL_SRAM_BYTES];
 /* Link/lease state used by the grouped adapter callbacks. */
 struct iwl8265_link *link;
 uint64_t epoch;
 unsigned epoch_valid,bar_held,contained,guard_failures;
 /* Device behavior and fault injection. */
 unsigned reset_count,rx_config_creations,rx_stops,rx_pointer_writes;
 unsigned rx_pages_written,rx_closed,rx_posted,rx_ring_checks;
 unsigned allow_dma,service_latency_us,alive_delay_us,require_uploads,required_uploads;
 unsigned uploads_pending,upload_count,uploads_stalled,drop_reply,auto_alive,alive_sent;
 unsigned alive_radio_blocked,rf_killed,leftover_rx,stuck_rx_busy,stall_tx_idle;
 unsigned stall_stop_master,corrupt_tx_descriptor,refuse_add_sta;
 uint32_t rx_config,rx_status,rx_timer;
 uint32_t rx_descriptor_reg,rx_status_reg;
 uint32_t upload_dest,upload_dma_low,upload_high_len,upload_descriptor,upload_length;
 unsigned upload_dest_set;
 uint64_t upload_dma,upload_start_us;
 uint32_t last_upload_dest,last_upload_length;
 uint64_t last_upload_dma;
 uint32_t tx_error;
 uint64_t time_us;
 uint32_t faults,irq_observations;
 /* Model DMA windows, register log, and device-consumed TX records. */
 struct iwl8265_model_dma dma[IWL8265_MODEL_MAX_DMA];
 unsigned dma_count;
 struct iwl8265_model_write log[IWL8265_MODEL_MAX_LOG];
 unsigned log_count;
 struct iwl8265_model_tx tx[IWL8265_MODEL_MAX_TX];
 unsigned tx_count,command_count,command_replies,join_tx_count;
 unsigned last_command_kind,last_nvm_count;
};
void iwl8265_model_init(struct iwl8265_model*);
void iwl8265_model_hard_reset(struct iwl8265_model*);
void iwl8265_model_sw_reset(struct iwl8265_model*);
void iwl8265_model_clear_log(struct iwl8265_model*);
void iwl8265_model_set_rf_kill(struct iwl8265_model*,int);
void iwl8265_model_set_leftover_rx(struct iwl8265_model*,int stuck_busy);
int iwl8265_model_irq_asserted(const struct iwl8265_model*);
int iwl8265_model_map_dma(struct iwl8265_model*,void*,uint64_t,size_t,enum iwl8265_model_dma_kind);
void *iwl8265_model_dma_ptr(const struct iwl8265_model*,uint64_t,size_t);
void *iwl8265_model_sram_ptr(struct iwl8265_model*,uint32_t,size_t);
int iwl8265_model_rx_ring_valid(struct iwl8265_model*,unsigned posted);
int iwl8265_model_push_mpdu(struct iwl8265_model*,const void*,size_t);
int iwl8265_model_send_alive(struct iwl8265_model*,int radio_blocked);
void iwl8265_model_tick(struct iwl8265_model*,unsigned us);

/* PCI configuration and BAR access used by the real driver callbacks. */
uint32_t iwl8265_model_cfg_read(void*,uint8_t,uint8_t,uint8_t,uint8_t);
int iwl8265_model_command(void*,uint16_t*);
int iwl8265_model_change(void*,uint16_t,uint16_t);
int iwl8265_model_dma_policy(void*);
int iwl8265_model_contain(void*,uint16_t,uint16_t);
int iwl8265_model_pci_change(struct iwl8265_model*,uint16_t,uint16_t);
int iwl8265_model_pci_contain(struct iwl8265_model*,uint16_t,uint16_t);
int iwl8265_model_mmio_read(struct iwl8265_model*,uint32_t,uint32_t*);
int iwl8265_model_mmio_write(struct iwl8265_model*,uint32_t,uint32_t);
int iwl8265_model_mmio_write8(struct iwl8265_model*,uint32_t,uint8_t);
int iwl8265_model_prph_get(const struct iwl8265_model*,uint32_t,uint32_t*);
int iwl8265_model_rx_read(void*,uint32_t,uint32_t*);
int iwl8265_model_rx_write(void*,uint32_t,uint32_t);
int iwl8265_model_rx_wait(void*,unsigned);
int iwl8265_model_rx_publish(void*);
void iwl8265_model_rx_io(struct iwl8265_model*,struct iwl8265_rx_io*);

/* Grouped command BAR callbacks; the model is bound to the real link. */
void iwl8265_model_cmd_bar(struct iwl8265_model*,struct iwl8265_cmd_bar*);
#endif
