#ifndef VORA_FILE_MANAGER_H
#define VORA_FILE_MANAGER_H
#include "files.h"
#ifdef VORA_AMALGAM_FILES
#include "amalgam.h"
#endif
enum fm_mode { FM_LIST,FM_NEW_FILE,FM_NEW_DIR,FM_RENAME,FM_EDIT,FM_DELETE,FM_DISCARD,FM_PASTE_NAME };
enum fm_key { FM_UP,FM_DOWN,FM_ENTER,FM_BACK,FM_NEW,FM_FOLDER,FM_NAME,FM_REMOVE,FM_SAVE,FM_COPY,FM_CUT,FM_PASTE };
typedef struct { vf_store*store;
#ifdef VORA_AMALGAM_FILES
 va_fs*amalgam;
 uint64_t clipboard_generation;
 unsigned clipboard_id,clipboard_cut;
#endif
 unsigned open,mode,parent,selected,target,length,revision,status,changed,save_pending; char input[VF_BYTES+1]; } file_manager;
void fm_init(file_manager*);
void fm_bind(file_manager*,vf_store*);
#ifdef VORA_AMALGAM_FILES
void fm_bind_amalgam(file_manager*,va_fs*);
int fm_commit_amalgam(file_manager*);
#endif
typedef struct {unsigned kind,parent;uint64_t length;const char*name;} fm_entry;
int fm_info(const file_manager*,unsigned,fm_entry*);
unsigned fm_children(const file_manager*,unsigned);
unsigned fm_child(const file_manager*,unsigned,unsigned);
int fm_mounted(const file_manager*);
int fm_dirty(const file_manager*);
int fm_clipboard_enabled(const file_manager*);
unsigned fm_clipboard_mode(const file_manager*);
int fm_list_y(const file_manager*);
uint64_t fm_generation(const file_manager*);
void fm_toggle(file_manager*);
void fm_key(file_manager*,enum fm_key);
void fm_char(file_manager*,unsigned char);
void fm_bounds(int,int,int*,int*,int*,int*);
void fm_click(file_manager*,int,int,int,int);
#endif
