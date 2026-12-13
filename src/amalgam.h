#ifndef VORA_AMALGAM_H
#define VORA_AMALGAM_H
#include <stdint.h>
#define VA_BLOCK 512u
#define VA_NODES 64u
#define VA_EXTENTS 4u
#define VA_NAME 40u
#define VA_META_BLOCKS 16u
#define VA_DATA_START (1u+2u*(1u+VA_META_BLOCKS))
#define VA_GROUP_BLOCKS 4096u
#define VA_CACHE_SLOTS 4u
enum va_kind { VA_FREE, VA_DIR, VA_FILE };
typedef struct {uint64_t start,count;} va_extent;
typedef struct {unsigned kind,parent,used;uint64_t length;uint32_t crc;char name[VA_NAME];va_extent extent[VA_EXTENTS];} va_node;
typedef struct {va_node node[VA_NODES];} va_catalog;
typedef struct {void*ctx;uint64_t blocks;int(*read)(void*,uint64_t,void*);int(*write)(void*,uint64_t,const void*);int(*flush)(void*);} va_io;
typedef struct {uint64_t lba;unsigned valid;unsigned char bytes[VA_BLOCK];} va_cache;
typedef struct {va_catalog live,draft;va_io io;uint64_t generation;unsigned bank,mounted,transaction,prepared,error,next_cache;va_cache cache[VA_CACHE_SLOTS];} va_fs;
typedef int(*va_source)(void*,uint64_t,void*,unsigned);
void va_header(unsigned char[VA_BLOCK],uint64_t);
int va_mount(va_fs*,const va_io*);
int va_begin(va_fs*);
void va_abort(va_fs*);
unsigned va_find(const va_fs*,unsigned,const char*);
unsigned va_create(va_fs*,unsigned,const char*,unsigned);
int va_move(va_fs*,unsigned,unsigned,const char*);
int va_remove(va_fs*,unsigned);
int va_replace(va_fs*,unsigned,uint64_t,va_source,void*);
/* Copy a committed regular file to a new draft entry, streaming checked bytes. */
unsigned va_clone(va_fs*,unsigned,unsigned,const char*);
int va_commit(va_fs*);
int va_read(va_fs*,unsigned,uint64_t,void*,unsigned);
int va_verify(va_fs*,unsigned);
#endif
