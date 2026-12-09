#include "uefi_8265_firmware.h"
enum { BS_HANDLE_PROTOCOL=16 };
struct loaded_image {
 uint32_t revision;
 handle parent;
 struct system_table*s;
 handle device;
};
struct efi_file {
 uint64_t revision;
 status (*open)(struct efi_file*,struct efi_file**,const uint16_t*,uint64_t,uint64_t);
 status (*close)(struct efi_file*);
 void*delete;
 status (*read)(struct efi_file*,size_t*,void*);
};
struct efi_fs {uint64_t revision;status (*root)(struct efi_fs*,struct efi_file**);};
typedef status (*get_fn)(handle,const struct guid*,void**);
static const struct guid loaded_id={0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_id={0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
_Static_assert(offsetof(struct loaded_image,device)==24,"Loaded Image ABI");
_Static_assert(offsetof(struct efi_file,read)==32,"EFI_FILE_PROTOCOL ABI");
int efi_8265_firmware(handle image,struct system_table*s,void*buf,size_t capacity){
 if(!s||!s->boot||!image||!buf||capacity!=IWL8265_FIRMWARE_BYTES)return 0;
 get_fn get=(get_fn)s->boot->fn[BS_HANDLE_PROTOCOL];
 struct loaded_image*l=0,*parent=0;
 if(!get||get(image,&loaded_id,(void**)&l)||!l)return 0;
 /* The signed chooser is the only expected parent if loaded from memory.
    If both DeviceHandles are present, they must describe the same volume. */
 handle dev=l->device;
 if(l->parent&&!get(l->parent,&loaded_id,(void**)&parent)&&parent&&parent->device){
  if(dev&&dev!=parent->device)return 0;
  dev=parent->device;
 }
 struct efi_fs*fs=0;struct efi_file *root=0,*file=0;
 if(!dev||get(dev,&fs_id,(void**)&fs)||!fs||!fs->root||fs->root(fs,&root)||!root)return 0;
 int ok=0;
 if(root->open&&root->close&&!root->open(root,&file,L"\\VORAMNIA\\FW8265.BIN",1,0)&&file){
  size_t obtained=capacity,trailing=1;unsigned char end=0;
  ok=file->read&&file->close&&!file->read(file,&obtained,buf)&&obtained==capacity&&
      !file->read(file,&trailing,&end)&&!trailing;
  if(!file->close||file->close(file))ok=0;
 }
 if(!root->close||root->close(root))ok=0;
 return ok;
}
