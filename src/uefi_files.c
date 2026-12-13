#include "uefi_files.h"
struct loaded_image {uint32_t revision;handle parent;struct system_table*system;handle device;};
struct efi_file {
 uint64_t revision;
 status (*open)(struct efi_file*,struct efi_file**,const uint16_t*,uint64_t,uint64_t);
 status (*close)(struct efi_file*);
 void*delete;
 status (*read)(struct efi_file*,size_t*,void*);
 status (*write)(struct efi_file*,size_t*,const void*);
 void*get_position;
 status (*set_position)(struct efi_file*,uint64_t);
 void*get_info,*set_info;
 status (*flush)(struct efi_file*);
};
struct efi_fs {uint64_t revision;status (*root)(struct efi_fs*,struct efi_file**);};
typedef status (*get_fn)(handle,const struct guid*,void**);
static const struct guid loaded_id={0x5b1b31a1,0x9562,0x11d2,{0x8e,0x3f,0,0xa0,0xc9,0x69,0x72,0x3b}};
static const struct guid fs_id={0x964e5b22,0x6459,0x11d2,{0x8e,0x39,0,0xa0,0xc9,0x69,0x72,0x3b}};
_Static_assert(offsetof(struct loaded_image,device)==24,"loaded image ABI");
_Static_assert(offsetof(struct efi_file,set_position)==56,"file position ABI");
_Static_assert(offsetof(struct efi_file,flush)==80,"file flush ABI");
static int fault(efi_files*f){f->fault=1;return 0;}
static int rd(void*c,unsigned n,void*p){
 efi_files*f=c;if(!f||!f->file||f->fault||n>=VF_VOLUME_BLOCKS||!p)return 0;
 size_t size=VF_BLOCK;
 if(f->file->set_position(f->file,(uint64_t)n*VF_BLOCK)||f->file->read(f->file,&size,p)||size!=VF_BLOCK)return fault(f);
 return 1;
}
static int wr(void*c,unsigned n,const void*p){
 efi_files*f=c;if(!f||!f->file||f->fault||!n||n>=VF_VOLUME_BLOCKS||!p)return 0;
 size_t size=VF_BLOCK;
 if(f->file->set_position(f->file,(uint64_t)n*VF_BLOCK)||f->file->write(f->file,&size,p)||size!=VF_BLOCK)return fault(f);
 return 1;
}
static int fl(void*c){efi_files*f=c;if(!f||!f->file||f->fault)return 0;return f->file->flush(f->file)?fault(f):1;}
int efi_files_close(efi_files*f){if(!f||!f->file)return 0;struct efi_file*p=f->file;f->file=0;return p->close&&p->close(p)==0;}
int efi_files_open(efi_files*f,handle image,struct system_table*s,vf_io*out){
 if(!f||!image||!s||!s->boot||!out)return 0;
 f->file=0;f->fault=0;
 get_fn get=(get_fn)s->boot->fn[16];struct loaded_image*l=0;
 if(!get||get(image,&loaded_id,(void**)&l)||!l||!l->device)return 0;
 struct efi_fs*fs=0;struct efi_file*root=0,*file=0;
 if(get(l->device,&fs_id,(void**)&fs)||!fs||!fs->root||fs->root(fs,&root)||!root)return 0;
 /* READ | WRITE, deliberately no CREATE; never format or resize. */
 int ok=root->open&&root->close&&!root->open(root,&file,L"\\VORA-DAT.BIN",3,0)&&file;
 if(!root->close||root->close(root))ok=0;
 if(!ok||!file||!file->close||!file->read||!file->write||!file->set_position||!file->flush){if(file&&file->close)file->close(file);return 0;}
 unsigned char b[VF_BLOCK],expected[VF_BLOCK];size_t n=VF_BLOCK;
 vf_format_header(expected);
 ok=!file->set_position(file,0)&&!file->read(file,&n,b)&&n==VF_BLOCK;
 for(unsigned i=0;ok&&i<VF_BLOCK;i++)if(b[i]!=expected[i])ok=0;
 n=1;
 if(ok&&(file->set_position(file,(uint64_t)VF_VOLUME_BLOCKS*VF_BLOCK-1)||file->read(file,&n,b)||n!=1))ok=0;
 n=1;
 if(ok&&(file->read(file,&n,b)||n!=0))ok=0;
 if(!ok){file->close(file);return 0;}
 f->file=file;*out=(vf_io){f,rd,wr,fl};return 1;
}
