#ifndef VORAMNIA_UEFI_SIGNED_OFFER_H
#define VORAMNIA_UEFI_SIGNED_OFFER_H
#include <stddef.h>
#include <stdint.h>
/* The first 48 bytes are the existing VORAUSB1 signed USB manifest. */
enum { SIGNED_OFFER_MANIFEST=48, SIGNED_OFFER_LENGTH=112, SIGNED_OFFER_LIMIT=256*1024 };
struct signed_offer { uint32_t version, length; unsigned char digest[32]; };
int signed_offer_open(struct signed_offer*,const unsigned char *data,size_t,
                      const unsigned char key[32],uint32_t installed);
int signed_offer_matches(const struct signed_offer*,const unsigned char*,size_t);
#endif
