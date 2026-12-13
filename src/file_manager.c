#include "file_manager.h"
static void bump(file_manager*f){f->revision++;}
static void mode(file_manager*f,unsigned m){f->mode=m;f->length=0;f->input[0]=0;f->changed=0;f->status=0;bump(f);}
void fm_init(file_manager*f){unsigned char*p=(unsigned char*)f;for(unsigned i=0;i<sizeof *f;i++)p[i]=0;f->revision=1;}
void fm_bind(file_manager*f,vf_store*s){f->store=s;f->parent=f->selected=0;mode(f,FM_LIST);}
static unsigned selected(const file_manager*f){return vf_child(f->store,f->parent,f->selected);}
static void clamp(file_manager*f){unsigned n=vf_children(f->store,f->parent);if(f->selected>=n)f->selected=n?n-1:0;}
static void close(file_manager*f){f->open=0;mode(f,FM_LIST);}
void fm_toggle(file_manager*f){if(f->open){if(f->mode==FM_EDIT&&f->changed){f->mode=FM_DISCARD;bump(f);}else if(f->mode==FM_DISCARD){f->mode=FM_EDIT;bump(f);}else close(f);}else{f->open=1;mode(f,FM_LIST);clamp(f);}}
static void load_input(file_manager*f,const unsigned char*p,unsigned n){f->length=n;for(unsigned i=0;i<n;i++)f->input[i]=(char)p[i];f->input[n]=0;}
static int ready(const file_manager*f){return f->store&&f->store->mounted&&!f->store->error;}
void fm_key(file_manager*f,enum fm_key key){
 if(!f->open)return;
 if(f->mode==FM_DISCARD){if(key==FM_ENTER)mode(f,FM_LIST);else if(key==FM_BACK){f->mode=FM_EDIT;bump(f);}return;}
 if(key==FM_BACK){
  if(f->mode==FM_EDIT&&f->changed){f->mode=FM_DISCARD;bump(f);}
  else if(f->mode!=FM_LIST)mode(f,FM_LIST);
  else if(f->parent&&f->store){f->parent=f->store->e[f->parent-1].parent;f->selected=0;bump(f);}
  else close(f);
  return;
 }
 if(key==FM_SAVE){
  if(!ready(f)){f->status=3;bump(f);return;}
  if(f->mode==FM_EDIT){if(!vf_write(f->store,f->target,f->input,f->length)){f->status=2;bump(f);return;}f->changed=0;}
  else if(f->mode!=FM_LIST)return;
  f->save_pending=1;f->status=0;bump(f);return;
 }
 if(f->mode!=FM_LIST){
  if(key!=FM_ENTER||!ready(f))return;
  unsigned id=0;
  if(f->mode==FM_NEW_FILE||f->mode==FM_NEW_DIR){id=vf_create(f->store,f->parent,f->input,f->mode==FM_NEW_DIR?VF_DIRECTORY:VF_FILE);}
  else if(f->mode==FM_RENAME)id=vf_rename(f->store,f->target,f->input)?f->target:0;
  else if(f->mode==FM_DELETE)id=vf_remove(f->store,f->target)?f->target:0;
  else return;
  if(!id){f->status=2;bump(f);return;}
  mode(f,FM_LIST);clamp(f);return;
 }
 unsigned n=vf_children(f->store,f->parent),id=selected(f);
 switch(key){
 case FM_UP:if(f->selected)f->selected--;break;
 case FM_DOWN:if(f->selected+1<n)f->selected++;break;
 case FM_ENTER:
  if(id){vf_entry*e=&f->store->e[id-1];if(e->kind==VF_DIRECTORY){f->parent=id;f->selected=0;}else{
   for(unsigned i=0;i<e->length;i++)if(e->data[i]!='\n'&&(e->data[i]<32||e->data[i]>126)){f->status=4;bump(f);return;}
   mode(f,FM_EDIT);f->target=id;load_input(f,e->data,e->length);
  }}break;
 case FM_NEW:case FM_FOLDER:if(ready(f))mode(f,key==FM_NEW?FM_NEW_FILE:FM_NEW_DIR);else f->status=3;break;
 case FM_NAME:if(id&&ready(f)){mode(f,FM_RENAME);f->target=id;const char*s=f->store->e[id-1].name;unsigned n=0;while(s[n])n++;load_input(f,(const unsigned char*)s,n);}break;
 case FM_REMOVE:if(id&&ready(f)){mode(f,FM_DELETE);f->target=id;}break;
 default:break;
 }
 bump(f);
}
void fm_char(file_manager*f,unsigned char ch){
 if(!f->open)return;
 if(ch=='\n'&&f->mode!=FM_EDIT){fm_key(f,FM_ENTER);return;}
 if(f->mode!=FM_EDIT&&f->mode!=FM_NEW_FILE&&f->mode!=FM_NEW_DIR&&f->mode!=FM_RENAME)return;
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
 if(f->mode==FM_LIST&&x>=12&&x<ww-12&&y>=82&&y<hh-65){unsigned rows=(unsigned)(hh-147)/24;if(!rows)return;unsigned first=f->selected/rows*rows;unsigned pos=first+(unsigned)(y-82)/24;if(pos<vf_children(f->store,f->parent)){if(pos==f->selected)fm_key(f,FM_ENTER);else{f->selected=pos;bump(f);}}}
}
