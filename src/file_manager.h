#ifndef VORA_FILE_MANAGER_H
#define VORA_FILE_MANAGER_H
#include "files.h"
enum fm_mode { FM_LIST,FM_NEW_FILE,FM_NEW_DIR,FM_RENAME,FM_EDIT,FM_DELETE,FM_DISCARD };
enum fm_key { FM_UP,FM_DOWN,FM_ENTER,FM_BACK,FM_NEW,FM_FOLDER,FM_NAME,FM_REMOVE,FM_SAVE };
typedef struct { vf_store*store; unsigned open,mode,parent,selected,target,length,revision,status,changed,save_pending; char input[VF_BYTES+1]; } file_manager;
void fm_init(file_manager*);
void fm_bind(file_manager*,vf_store*);
void fm_toggle(file_manager*);
void fm_key(file_manager*,enum fm_key);
void fm_char(file_manager*,unsigned char);
void fm_bounds(int,int,int*,int*,int*,int*);
void fm_click(file_manager*,int,int,int,int);
#endif
