#ifndef VORA_FILES_H
#define VORA_FILES_H
#include <stdint.h>
#define VF_COUNT 16u
#define VF_BYTES 4096u
#define VF_NAME 48u
#define VF_BLOCK 512u
#define VF_RECORD (64u+VF_BYTES)
#define VF_PAYLOAD_BLOCKS (VF_COUNT*VF_RECORD/VF_BLOCK)
#define VF_BANK_BLOCKS (1u+VF_PAYLOAD_BLOCKS)
#define VF_VOLUME_BLOCKS (1u+2u*VF_BANK_BLOCKS)
enum vf_kind { VF_UNUSED, VF_DIRECTORY, VF_FILE };
typedef struct { unsigned kind,parent,length; char name[VF_NAME]; unsigned char data[VF_BYTES]; } vf_entry;
typedef struct { vf_entry e[VF_COUNT]; uint64_t generation; unsigned bank,mounted,dirty,error; } vf_store;
typedef struct {void*ctx;int(*read)(void*,unsigned,void*);int(*write)(void*,unsigned,const void*);int(*flush)(void*);} vf_io;
void vf_init(vf_store*);
int vf_valid(const vf_store*);
unsigned vf_find(const vf_store*,unsigned,const char*);
unsigned vf_create(vf_store*,unsigned,const char*,unsigned);
int vf_write(vf_store*,unsigned,const void*,unsigned);
int vf_rename(vf_store*,unsigned,const char*);
int vf_remove(vf_store*,unsigned);
unsigned vf_child(const vf_store*,unsigned,unsigned);
unsigned vf_children(const vf_store*,unsigned);
void vf_format_header(unsigned char[VF_BLOCK]);
int vf_mount(vf_store*,vf_store*,const vf_io*);
int vf_save(vf_store*,vf_store*,const vf_io*);
#endif
