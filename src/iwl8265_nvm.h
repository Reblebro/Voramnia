#ifndef VORAMNIA_IWL8265_NVM_H
#define VORAMNIA_IWL8265_NVM_H
#include "iwl8265_upload.h"
#include "iwl8265_fw_profile.h"

enum { IWL_NVM_LIMIT=32768, IWL_NVM_CHUNK=2048, IWL_NVM_WIRE=12, IWL_NVM_SECTIONS=6 };
enum iwl_nvm_result { IWL_NVM_ERROR=-1, IWL_NVM_IGNORE=0, IWL_NVM_ACCEPTED=1, IWL_NVM_COMPLETE=2 };
struct iwl_nvm_section { uint16_t kind,begin,length; };
struct iwl_nvm_reader {
 uint8_t *bytes;
 size_t used;
 struct iwl_nvm_section sections[IWL_NVM_SECTIONS];
 uint16_t requested,sequence;
 uint8_t queue,index,current,pending,failed,complete;
};
/* Wire codec only: no MMIO, DMA, printing, storage, association or RF commands.
 * Caller must own and hold a fresh command queue and a live pinned INIT image.
 * Not currently called by the hardware trial. */
int iwl8265_nvm_begin(struct iwl_nvm_reader*,unsigned,enum iwl8265_alive_state,
                      const struct iwl8265_fw_profile*,void*,size_t);
/* One read-only cached request at a time. Caller posts the bytes via the
 * transport or aborts. Do not reuse a reader across a reset or queue epoch. */
int iwl8265_nvm_next(struct iwl_nvm_reader*,uint8_t[IWL_NVM_WIRE]);
enum iwl_nvm_result iwl8265_nvm_receive(struct iwl_nvm_reader*,const void*,size_t);
void iwl8265_nvm_abort(struct iwl_nvm_reader*);
#endif
