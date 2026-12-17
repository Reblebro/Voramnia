#ifndef VORAMNIA_WIFI_CRYPTO_H
#define VORAMNIA_WIFI_CRYPTO_H
#include <stddef.h>
#include <stdint.h>

/* Small freestanding primitives used only for WPA2-PSK key derivation and
 * EAPOL integrity checks. No key material is logged or exported. */
struct wifi_sha1 { uint32_t h[5]; uint64_t bytes; uint8_t block[64]; size_t used; };
void wifi_sha1_init(struct wifi_sha1*);
void wifi_sha1_update(struct wifi_sha1*,const void*,size_t);
void wifi_sha1_final(struct wifi_sha1*,uint8_t[20]);
void wifi_hmac_sha1(const void*,size_t,const void*,size_t,uint8_t[20]);
int wifi_pbkdf2_sha1(const void*,size_t,const void*,size_t,unsigned,uint8_t*,size_t);
void wifi_wpa2_pmk(const void*,size_t,const void*,size_t,uint8_t[32]);
void wifi_wpa2_prf(const uint8_t[32],const uint8_t*,size_t,const uint8_t*,size_t,
                   uint8_t*,size_t);
void wifi_wpa2_ptk(const uint8_t[32],const uint8_t[6],const uint8_t[6],
                   const uint8_t[32],const uint8_t[32],uint8_t[48]);
/* Constant-time equality; returns 1 for equal buffers. */
int wifi_equal(const void*,const void*,size_t);
/* RFC 3394 AES-128 key unwrap. Returns output length, or 0 on failure. */
size_t wifi_aes_key_unwrap(const uint8_t[16],const void*,size_t,void*,size_t);
void wifi_secure_wipe(void*,size_t);
#endif
