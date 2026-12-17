#ifndef VORAMNIA_NATIVE_UPDATE_STORE_H
#define VORAMNIA_NATIVE_UPDATE_STORE_H
#include <stddef.h>
#include <stdint.h>
#include "signed_update.h"
struct update_snapshot;

/* RAM-backed signed update store for the post-ExitBootServices native trial.
 * It serves the pre-boot USB snapshot plus the fetched incoming package and
 * calls the existing signed_update_stage verifier/stager. */
unsigned char *native_update_payload(void);
size_t native_update_payload_cap(void);
int native_update_stage_cb(void *ctx,const unsigned char *manifest,size_t manifest_len,
 const unsigned char *sig,size_t sig_len,const unsigned char *payload,size_t payload_len,
 struct signed_update_report *report);
#endif
