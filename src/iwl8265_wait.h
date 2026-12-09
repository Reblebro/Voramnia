#ifndef VORAMNIA_IWL8265_WAIT_H
#define VORAMNIA_IWL8265_WAIT_H
enum {
 IWL_FW_CHUNK_US=5000000, IWL_FW_ALIVE_US=2000000, IWL_FW_TOTAL_US=15000000,
 IWL_FW_CHUNK_STEP=50, IWL_FW_ALIVE_STEP=1000
};
enum iwl_wait_state { IWL_WAIT_FAULT=-2, IWL_WAIT_CLOCK=-1, IWL_WAIT_TIMEOUT=0, IWL_WAIT_READY=1 };
struct iwl_wait_ops {
 int (*begin)(void*,unsigned);
 /* Sample the measured timeout and health. Force a fresh health check
    on the poll that would accept a completion instead of using a cache. */
 enum iwl_wait_state (*poll)(void*,int force);
};
#endif
