#include "uefi_signed_offer.h"
#include "update_manifest.h"
#include "monocypher-ed25519.h"
#ifndef VORAMNIA_SIGNED_RELAY_LAB
#error This entry is not yet a physical-release verifier
#endif
static uint32_t le32(const unsigned char*p){
 return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
int signed_offer_open(struct signed_offer*offer,const unsigned char*p,size_t n,
                      const unsigned char key[32],uint32_t installed){
 static const unsigned char wire[]={'V','O','R','A','U','S','B','1'};
 if(!offer||!p||!key||n!=SIGNED_OFFER_LENGTH)return 0;
 offer->version=offer->length=0;
 for(unsigned i=0;i<sizeof wire;i++)if(p[i]!=wire[i])return 0;
 uint32_t v=le32(p+8),len=le32(p+12);
 if(v<=installed||len<128||len>SIGNED_OFFER_LIMIT)return 0;
 if(crypto_ed25519_check(p+SIGNED_OFFER_MANIFEST,key,p,SIGNED_OFFER_MANIFEST)!=0)return 0;
 offer->version=v;offer->length=len;
 for(unsigned i=0;i<32;i++)offer->digest[i]=p[16+i];
 return 1;
}
int signed_offer_matches(const struct signed_offer*offer,const unsigned char*image,size_t n){
 if(!offer||!offer->version||!image||n<128||n>SIGNED_OFFER_LIMIT||n!=offer->length)return 0;
 unsigned char found[32];update_sha256(image,n,found);
 unsigned different=0;
 for(unsigned i=0;i<32;i++)different|=found[i]^offer->digest[i];
 return different==0;
}
