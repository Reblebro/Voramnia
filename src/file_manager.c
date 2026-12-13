#include "file_manager.h"
static void bump(file_manager*f){f->revision++;}
static void mode(file_manager*f,unsigned m){f->mode=m;f->length=0;f->input[0]=0;f->changed=0;f->status=0;bump(f);}
void fm_init(file_manager*f){unsigned char*p=(unsigned char*)f;for(unsigned i=0;i<sizeof *f;i++)p[i]=0;f->revision=1;}
void fm_bind(file_manager*f,vf_store*s){f->store=s;f->parent=f->selected=0;mode(f,FM_LIST);}
#ifdef VORA_AMALGAM_FILES
void fm_bind_amalgam(file_manager*f,va_fs*a){f->store=0;f->amalgam=a;f->clipboard_id=f->clipboard_cut=0;f->clipboard_generation=0;f->parent=f->selected=0;mode(f,FM_LIST);}
static const va_catalog* catalog(const file_manager*f){return f->amalgam->transaction?&f->amalgam->draft:&f->amalgam->live;}
static int transaction(file_manager*f){return f->amalgam->transaction||va_begin(f->amalgam);}
static int text_source(void*c,uint64_t off,void*p,unsigned n){const unsigned char*s=c;unsigned char*b=p;for(unsigned i=0;i<n;i++)b[i]=s[off+i];return 1;}
int fm_commit_amalgam(file_manager*f){int ok=f->amalgam&&f->amalgam->mounted&&!f->amalgam->error&&(!f->amalgam->transaction||va_commit(f->amalgam));if(ok&&f->clipboard_generation!=f->amalgam->generation)f->clipboard_id=0;return ok;}
#endif
int fm_mounted(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return f->amalgam->mounted;
#endif
 return f->store&&f->store->mounted;
}
int fm_clipboard_enabled(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 return f->amalgam&&f->amalgam->mounted;
#else
 (void)f;return 0;
#endif
}
unsigned fm_clipboard_mode(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 return f->amalgam&&f->clipboard_id&&f->clipboard_generation==f->amalgam->generation?(f->clipboard_cut?2u:1u):0;
#else
 (void)f;return 0;
#endif
}
int fm_list_y(const file_manager*f){return fm_clipboard_enabled(f)?118:82;}
int fm_dirty(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return f->amalgam->transaction;
#endif
 return f->store&&f->store->dirty;
}
uint64_t fm_generation(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return f->amalgam->generation;
#endif
 return f->store?f->store->generation:0;
}
int fm_info(const file_manager*f,unsigned id,fm_entry*out){
 if(!id||!out||!fm_mounted(f))return 0;
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam){if(id>VA_NODES)return 0;const va_node*a=&catalog(f)->node[id-1];if(!a->kind)return 0;out->kind=a->kind;out->parent=a->parent;out->length=a->length;out->name=a->name;return 1;}
#endif
 if(id>VF_COUNT)return 0;
 const vf_entry*a=&f->store->e[id-1];if(!a->kind)return 0;out->kind=a->kind;out->parent=a->parent;out->length=a->length;out->name=a->name;return 1;
}
unsigned fm_child(const file_manager*f,unsigned parent,unsigned pos){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam){for(unsigned i=0;i<VA_NODES;i++){const va_node*a=&catalog(f)->node[i];if(a->kind&&a->parent==parent){if(!pos)return i+1;pos--;}}return 0;}
#endif
 return vf_child(f->store,parent,pos);
}
unsigned fm_children(const file_manager*f,unsigned parent){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam){unsigned n=0;for(unsigned i=0;i<VA_NODES;i++){const va_node*a=&catalog(f)->node[i];if(a->kind&&a->parent==parent)n++;}return n;}
#endif
 return vf_children(f->store,parent);
}
static unsigned selected(const file_manager*f){return fm_child(f,f->parent,f->selected);}
static void clamp(file_manager*f){unsigned n=fm_children(f,f->parent);if(f->selected>=n)f->selected=n?n-1:0;}
static void close(file_manager*f){f->open=0;mode(f,FM_LIST);}
void fm_toggle(file_manager*f){if(f->open){if(f->mode==FM_EDIT&&f->changed){f->mode=FM_DISCARD;bump(f);}else if(f->mode==FM_DISCARD){f->mode=FM_EDIT;bump(f);}else close(f);}else{f->open=1;mode(f,FM_LIST);clamp(f);}}
static void load_input(file_manager*f,const unsigned char*p,unsigned n){f->length=n;for(unsigned i=0;i<n;i++)f->input[i]=(char)p[i];f->input[n]=0;}
static int ready(const file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return f->amalgam->mounted&&!f->amalgam->error;
#endif
 return f->store&&f->store->mounted&&!f->store->error;
}
static unsigned create(file_manager*f,unsigned kind){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return transaction(f)?va_create(f->amalgam,f->parent,f->input,kind):0;
#endif
 return vf_create(f->store,f->parent,f->input,kind);
}
static int rename_entry(file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return transaction(f)&&va_move(f->amalgam,f->target,f->parent,f->input);
#endif
 return vf_rename(f->store,f->target,f->input);
}
static int remove_entry(file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return transaction(f)&&va_remove(f->amalgam,f->target);
#endif
 return vf_remove(f->store,f->target);
}
static int write_entry(file_manager*f){
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam)return transaction(f)&&va_replace(f->amalgam,f->target,f->length,text_source,f->input);
#endif
 return vf_write(f->store,f->target,f->input,f->length);
}
static int open_text(file_manager*f,unsigned id,uint64_t length){
 if(length>VF_BYTES){f->status=5;bump(f);return 0;}
#ifdef VORA_AMALGAM_FILES
 if(f->amalgam){
  if(length&&!va_read(f->amalgam,id,0,f->input,(unsigned)length)){f->status=3;bump(f);return 0;}
  f->length=(unsigned)length;f->input[length]=0;
 }else
#endif
 {load_input(f,f->store->e[id-1].data,(unsigned)length);}
 for(unsigned i=0;i<f->length;i++)if(f->input[i]!='\n'&&((unsigned char)f->input[i]<32||(unsigned char)f->input[i]>126)){f->status=4;bump(f);return 0;}
 f->mode=FM_EDIT;f->target=id;f->changed=f->status=0;bump(f);return 1;
}
void fm_key(file_manager*f,enum fm_key key){
 if(!f->open)return;
 if(f->mode==FM_DISCARD){if(key==FM_ENTER)mode(f,FM_LIST);else if(key==FM_BACK){f->mode=FM_EDIT;bump(f);}return;}
 if(key==FM_BACK){
  if(f->mode==FM_EDIT&&f->changed){f->mode=FM_DISCARD;bump(f);}
  else if(f->mode!=FM_LIST)mode(f,FM_LIST);
  else if(f->parent){fm_entry e;if(fm_info(f,f->parent,&e))f->parent=e.parent;else f->parent=0;f->selected=0;bump(f);}
  else close(f);
  return;
 }
 if(key==FM_SAVE){
  if(!ready(f)){f->status=3;bump(f);return;}
  if(f->mode==FM_EDIT){if(!write_entry(f)){f->status=2;bump(f);return;}f->changed=0;}
  else if(f->mode!=FM_LIST)return;
  f->save_pending=1;f->status=0;bump(f);return;
 }
 if(f->mode!=FM_LIST){
  if(key!=FM_ENTER||!ready(f))return;
  unsigned id=0;
  if(f->mode==FM_NEW_FILE||f->mode==FM_NEW_DIR){id=create(f,f->mode==FM_NEW_DIR?VF_DIRECTORY:VF_FILE);}
  else if(f->mode==FM_RENAME)id=rename_entry(f)?f->target:0;
  else if(f->mode==FM_DELETE)id=remove_entry(f)?f->target:0;
#ifdef VORA_AMALGAM_FILES
  else if(f->mode==FM_PASTE_NAME&&f->amalgam){
   if(!fm_clipboard_mode(f)||f->amalgam->transaction||!va_begin(f->amalgam)){f->status=6;bump(f);return;}
   if(f->clipboard_cut){id=va_move(f->amalgam,f->clipboard_id,f->parent,f->input)?f->clipboard_id:0;}
   else id=va_clone(f->amalgam,f->clipboard_id,f->parent,f->input);
   if(!id&&!f->amalgam->error)va_abort(f->amalgam);
   if(id)f->clipboard_id=0;
  }
#endif
  else return;
  if(!id){f->status=2;bump(f);return;}
  mode(f,FM_LIST);clamp(f);return;
 }
 unsigned n=fm_children(f,f->parent),id=selected(f);
 switch(key){
 case FM_UP:if(f->selected)f->selected--;break;
 case FM_DOWN:if(f->selected+1<n)f->selected++;break;
 case FM_ENTER:
  {fm_entry e;if(fm_info(f,id,&e)){if(e.kind==VF_DIRECTORY){f->parent=id;f->selected=0;}else open_text(f,id,e.length);}}break;
 case FM_NEW:case FM_FOLDER:if(ready(f))mode(f,key==FM_NEW?FM_NEW_FILE:FM_NEW_DIR);else f->status=3;break;
 case FM_NAME:if(id&&ready(f)){mode(f,FM_RENAME);f->target=id;fm_entry e;if(!fm_info(f,id,&e))return;const char*s=e.name;unsigned n=0;while(s[n])n++;load_input(f,(const unsigned char*)s,n);}break;
 case FM_REMOVE:if(id&&ready(f)){mode(f,FM_DELETE);f->target=id;}break;
#ifdef VORA_AMALGAM_FILES
 case FM_COPY:case FM_CUT:
  if(f->amalgam&&ready(f)&&id){
   fm_entry e;if(f->amalgam->transaction){f->status=6;break;}
   if(!fm_info(f,id,&e)||(key==FM_COPY&&e.kind!=VA_FILE)){f->status=7;break;}
   f->clipboard_id=id;f->clipboard_cut=key==FM_CUT;f->clipboard_generation=f->amalgam->generation;f->status=0;
  }break;
 case FM_PASTE:
  if(f->amalgam&&ready(f)){
   if(f->amalgam->transaction){f->status=6;break;}
   fm_entry e;if(!fm_clipboard_mode(f)||!fm_info(f,f->clipboard_id,&e)){f->status=7;break;}
   mode(f,FM_PASTE_NAME);unsigned n=0;while(e.name[n])n++;load_input(f,(const unsigned char*)e.name,n);
  }break;
#endif
 default:break;
 }
 bump(f);
}
void fm_char(file_manager*f,unsigned char ch){
 if(!f->open)return;
 if(ch=='\n'&&f->mode!=FM_EDIT){fm_key(f,FM_ENTER);return;}
 if(f->mode!=FM_EDIT&&f->mode!=FM_NEW_FILE&&f->mode!=FM_NEW_DIR&&f->mode!=FM_RENAME&&f->mode!=FM_PASTE_NAME)return;
 unsigned cap=f->mode==FM_EDIT?VF_BYTES:VF_NAME-1;
 if(ch==8){if(f->length)f->input[--f->length]=0;else return;}
 else{if((ch!='\n'||f->mode!=FM_EDIT)&&(ch<32||ch>126))return;if(f->length>=cap)return;f->input[f->length++]=(char)ch;f->input[f->length]=0;}
 f->changed=1;f->status=0;bump(f);
}
void fm_bounds(int w,int h,int*x,int*y,int*ww,int*hh){*ww=w>=1920?1000:w-32<760?w-32:760;*hh=h-96<540?h-96:540;*x=(w-*ww)/2;*y=(h-*hh)/2;}
void fm_click(file_manager*f,int w,int h,int x,int y){
 int a,b,ww,hh;fm_bounds(w,h,&a,&b,&ww,&hh);x-=a;y-=b;
 if(x>=ww-32&&x<ww&&y>=0&&y<32){fm_key(f,FM_BACK);return;}
 if(y>=hh-40&&y<hh-10&&x>=12&&x<ww-12){
  if(f->mode==FM_LIST){unsigned j=(unsigned)(x-12)/((ww-24)/6);const enum fm_key keys[]={FM_NEW,FM_FOLDER,FM_NAME,FM_REMOVE,FM_SAVE,FM_BACK};if(j<6)fm_key(f,keys[j]);}
  else if(x<112){fm_key(f,f->mode==FM_EDIT?FM_SAVE:FM_ENTER);}
  else if(x<224){fm_key(f,FM_BACK);}
  return;
 }
 if(f->mode==FM_LIST&&fm_clipboard_enabled(f)&&y>=82&&y<110&&x>=12&&x<312){const enum fm_key keys[]={FM_COPY,FM_CUT,FM_PASTE};fm_key(f,keys[(x-12)/100]);return;}
 int top=fm_list_y(f);
 if(f->mode==FM_LIST&&x>=12&&x<ww-12&&y>=top&&y<hh-65){unsigned rows=(unsigned)(hh-65-top)/24;if(!rows)return;unsigned first=f->selected/rows*rows;unsigned pos=first+(unsigned)(y-top)/24;if(pos<fm_children(f,f->parent)){if(pos==f->selected)fm_key(f,FM_ENTER);else{f->selected=pos;bump(f);}}}
}
