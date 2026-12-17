#ifndef VORAMNIA_UPDATE_SNAPSHOT_H
#define VORAMNIA_UPDATE_SNAPSHOT_H
#include "signed_update.h"

/* Read-only copy of the USB update state taken before ExitBootServices.
 * The native trial cannot use UEFI file protocols after ExitBootServices,
 * so it verifies and stages against this snapshot in RAM. */
struct update_snapshot {
 uint8_t valid,has_owner,has_pin;
 unsigned char trusted_key_der[SIGNED_UPDATE_KEY_SIZE];
 unsigned char factory_key_der[SIGNED_UPDATE_KEY_SIZE];
 unsigned char pin_der[SIGNED_UPDATE_KEY_SIZE];
 unsigned char factory_marker[80];
 char active_sha[65],factory_sha[65];
 unsigned char active_manifest[SIGNED_UPDATE_MANIFEST_SIZE];
 unsigned char active_sig[SIGNED_UPDATE_SIGNATURE_SIZE];
 unsigned char factory_manifest[SIGNED_UPDATE_MANIFEST_SIZE];
 unsigned char factory_sig[SIGNED_UPDATE_SIGNATURE_SIZE];
 unsigned char active_payload[SIGNED_UPDATE_PAYLOAD_LIMIT];
 size_t active_len;
 unsigned char factory_payload[SIGNED_UPDATE_PAYLOAD_LIMIT];
 size_t factory_len;
};
#endif
