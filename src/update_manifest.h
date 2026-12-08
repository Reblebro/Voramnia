#ifndef VORAMNIA_UPDATE_MANIFEST_H
#define VORAMNIA_UPDATE_MANIFEST_H
#include <stddef.h>
#include <stdint.h>
#define UPDATE_MANIFEST_SIZE 64
#define UPDATE_ARTIFACT_LIMIT (512ULL*1024*1024)
enum update_arch { UPDATE_ARCH_X64=1, UPDATE_ARCH_ARM64=2 };
struct update_version { uint32_t major,minor,patch; };
struct update_manifest { struct update_version version; enum update_arch arch; uint64_t size; unsigned char sha256[32]; };
/* Structural parsing and integrity only. A separately trusted signature
 * verifier must authenticate the exact manifest bytes before any download
 * or installation. A successful digest comparison is not authorization. */
int update_manifest_parse(const unsigned char*,size_t,struct update_manifest*);
int update_version_compare(struct update_version,struct update_version);
int update_manifest_newer(const struct update_manifest*,enum update_arch,struct update_version);
int update_artifact_matches(const struct update_manifest*,const unsigned char*,size_t);
struct update_hash { uint32_t state[8]; uint64_t bytes; unsigned used; unsigned char tail[64]; };
void update_hash_init(struct update_hash*);
void update_hash_feed(struct update_hash*,const unsigned char*,size_t);
void update_hash_finish(struct update_hash*,unsigned char out[32]);
void update_sha256(const unsigned char*,size_t,unsigned char out[32]);
#endif
