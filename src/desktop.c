#include "desktop.h"
static vora_appearance visual(const struct desktop*d){return d->appearance_open?d->appearance_draft:d->appearance;}
int desktop_icon_w(const struct desktop*d){int n=(int)visual(d).icon_size+16;return n>112?n:112;}
int desktop_icon_h(const struct desktop*d){return (int)visual(d).icon_size+18;}
void desktop_appearance_bounds(const struct desktop*d,int*x,int*y,int*w,int*h){*w=d->w>=1440?840:d->w-32<680?d->w-32:680;*h=d->h-96<380?d->h-96:380;*x=(d->w-*w)/2;*y=(d->h-*h)/2;}

static int clamp(int x,int lo,int hi){ if(hi<lo)hi=lo; return x<lo?lo:x>hi?hi:x; }
static void project(struct desktop*d,int i){d->icons[i].x=clamp(d->preferred[i].x,0,d->w-desktop_icon_w(d));d->icons[i].y=clamp(d->preferred[i].y,TOP_H,d->h-BOTTOM_H-desktop_icon_h(d));}
void desktop_place(struct desktop*d,int i,int x,int y){if(i<0||i>=ICON_COUNT)return;d->preferred[i].x=clamp(x,0,d->w-desktop_icon_w(d));d->preferred[i].y=clamp(y,TOP_H,d->h-BOTTOM_H-desktop_icon_h(d));project(d,i);}
void desktop_resize(struct desktop*d,int w,int h){if(w<640||h<480||w>16384||h>16384)return;d->w=w;d->h=h;for(int i=0;i<ICON_COUNT;i++)project(d,i);d->mx=clamp(d->mx,0,w-1);d->my=clamp(d->my,0,h-1);d->drag=-1;}
static void default_layout(struct desktop*d){int rows=(d->h-TOP_H-BOTTOM_H-16)/(desktop_icon_h(d)+12);if(rows<1)rows=1;for(int i=0;i<ICON_COUNT;i++)desktop_place(d,i,24+(i/rows)*(desktop_icon_w(d)+12),TOP_H+16+(i%rows)*(desktop_icon_h(d)+12));}
void desktop_init(struct desktop*d,int w,int h){fm_init(&d->files);d->appearance=vora_presets[0];d->appearance_draft=d->appearance;d->appearance_open=d->appearance_confirm=d->appearance_row=d->appearance_locks=0;d->appearance_revision=1;d->appearance_seed=0x564f5241u;moros_ui_init(&d->moros);d->moros_open=0;d->w=w;d->h=h;d->selected=0;d->step=1;d->mx=w/2;d->my=h/2;d->drag=-1;d->grab_x=d->grab_y=0;d->buttons=d->mouse_visible=d->settings_open=0;d->update_check_result=UPDATE_IDLE;d->update_check_pending=d->update_request_pending=d->update_request_result=0;for(unsigned i=0;i<32;i++)d->offline.manifest_digest[i]=0;d->offline.status=OFFLINE_UNCHECKED;d->offline.version.major=d->offline.version.minor=d->offline.version.patch=0;d->settings_page=SETTINGS_UPDATES;d->notes_open=d->notes_storage=d->note.length=0;d->notes_status=NOTE_EMPTY;for(unsigned i=0;i<=NOTE_CAPACITY;i++)d->note.text[i]=0;unsigned char*hbytes=(unsigned char*)&d->hardware;for(unsigned i=0;i<sizeof d->hardware;i++)hbytes[i]=0;default_layout(d);}
int desktop_note_char(struct desktop*d,unsigned char c){
 if(!d->notes_open)return 0;
 if(c==8){if(!d->note.length)return 0;d->note.text[--d->note.length]=0;}
 else{if((c!='\n'&&(c<32||c>126))||d->note.length>=NOTE_CAPACITY)return 0;d->note.text[d->note.length++]=(char)c;d->note.text[d->note.length]=0;}
 d->notes_status=d->notes_storage?NOTE_DIRTY:NOTE_VOLATILE;return 1;
}
static void appearance_open(struct desktop*d){d->appearance_draft=d->appearance;d->appearance_open=1;d->appearance_confirm=0;d->appearance_row=0;d->appearance_revision++;d->drag=-1;}
static void appearance_finish(struct desktop*d,int apply){if(apply&&vora_appearance_valid(d->appearance_draft))d->appearance=d->appearance_draft;d->appearance_open=d->appearance_confirm=0;d->appearance_revision++;desktop_resize(d,d->w,d->h);}
static void appearance_action(struct desktop*d,enum action a){
 if(d->appearance_confirm){if(a==APPEARANCE_APPLY)appearance_finish(d,1);else if(a==LEFT)appearance_finish(d,0);else if(a==CLOSE_SETTINGS){d->appearance_confirm=0;d->appearance_revision++;}return;}
 switch(a){
 case CLOSE_SETTINGS:case SETTINGS:case MOROS:case NOTES:
  if(vora_appearance_equal(d->appearance,d->appearance_draft)){appearance_finish(d,0);return;}d->appearance_confirm=1;break;
 case UP:d->appearance_row=(d->appearance_row+6)%7;break;
 case DOWN:case NEXT:d->appearance_row=(d->appearance_row+1)%7;break;
 case LEFT:case RIGHT:vora_appearance_cycle(&d->appearance_draft,d->appearance_row,a==RIGHT?1:-1);break;
 case STEP:if(d->appearance_row)d->appearance_locks^=1u<<d->appearance_row;break;
 case MOROS_IMPORT:vora_appearance_mix(&d->appearance_draft,d->appearance_locks,&d->appearance_seed);break;
 case APPEARANCE_APPLY:appearance_finish(d,1);return;
 default:return;
 }
 d->appearance_revision++;
}
void desktop_action(struct desktop*d,enum action a){
 if(d->files.open){
  if(a==FILES){fm_toggle(&d->files);return;}
  switch(a){case UP:fm_key(&d->files,FM_UP);break;case DOWN:fm_key(&d->files,FM_DOWN);break;
   case APPEARANCE_APPLY:fm_key(&d->files,FM_ENTER);break;case CLOSE_SETTINGS:fm_key(&d->files,FM_BACK);break;
   case MOROS_FAVORITE:fm_key(&d->files,FM_NEW);break;case MOROS_IMPORT:fm_key(&d->files,FM_FOLDER);break;
   case MOROS_DETAILS:fm_key(&d->files,FM_NAME);break;case REQUEST_UPDATE:fm_key(&d->files,FM_COPY);break;case CANCEL_UPDATE:fm_key(&d->files,FM_CUT);break;case MOROS:fm_key(&d->files,FM_PASTE);break;case FILE_DELETE:fm_key(&d->files,FM_REMOVE);break;case SAVE:fm_key(&d->files,FM_SAVE);break;default:break;}
  return;
 }
 if(a==FILES&&!d->appearance_open&&!d->moros_open&&!d->notes_open){d->settings_open=0;d->drag=-1;fm_toggle(&d->files);return;}
 if(d->appearance_open){appearance_action(d,a);return;}
 if(a==MOROS){if(d->moros_open&&!moros_ui_request_close(&d->moros))return;d->moros_open=!d->moros_open;d->notes_open=0;d->settings_open=0;d->drag=-1;return;}
 if(d->moros_open){
  enum moros_key key;
  switch(a){case NEXT:key=MK_NEXT;break;case PREVIOUS:key=MK_PREV;break;
   case LEFT:key=MK_LEFT;break;case RIGHT:key=MK_RIGHT;break;case UP:key=MK_UP;break;
   case DOWN:key=MK_DOWN;break;case CLOSE_SETTINGS:key=MK_ESCAPE;break;case MOROS_FAVORITE:key=MK_FAVORITE;break;case MOROS_IMPORT:key=MK_IMPORT;break;case MOROS_DETAILS:key=MK_DETAILS;break;default:return;}
  if(moros_ui_key(&d->moros,key,d->w,d->h,0,0))d->moros_open=0;
  return;
 }
 if(a==NOTES){d->notes_open=!d->notes_open;d->settings_open=0;d->update_check_result=UPDATE_IDLE;d->drag=-1;return;}
 if(d->notes_open){if(a==CLOSE_SETTINGS)d->notes_open=0;return;}
 if(a==SETTINGS){d->settings_open=!d->settings_open;d->settings_page=SETTINGS_UPDATES;d->update_check_result=UPDATE_IDLE;d->drag=-1;return;}
 if(a==CLOSE_SETTINGS){d->settings_open=0;d->update_check_result=UPDATE_IDLE;return;}
 if(a==CHECK_UPDATES){if(d->settings_open&&d->settings_page==SETTINGS_UPDATES){d->update_check_pending=1;d->update_check_result=update_gate(UPDATE_CHECK,UPDATE_OWNER_LOCAL,0,0);}return;}
 if(a==REQUEST_UPDATE||a==CANCEL_UPDATE){
  if(d->settings_open&&d->settings_page==SETTINGS_UPDATES){
   if(a==CANCEL_UPDATE)d->update_request_pending=2;
   else if(d->update_check_result==UPDATE_NOT_READY&&d->offline.status==OFFLINE_UNAUTHENTICATED)d->update_request_pending=1;
  }
  return;
 }
 if(d->settings_open){
  if(a==NEXT)d->settings_page=(d->settings_page+1)%SETTINGS_PAGE_COUNT;
  else if(a==PREVIOUS)d->settings_page=(d->settings_page+SETTINGS_PAGE_COUNT-1)%SETTINGS_PAGE_COUNT;
  else if(a==STEP&&d->settings_page==SETTINGS_DESKTOP)d->step=d->step==1?16:1;
  else if(a==DOWN&&d->settings_page==SETTINGS_DESKTOP)appearance_open(d);
  return;
 }
 int i=d->selected,x=d->icons[i].x,y=d->icons[i].y;switch(a){case LEFT:x-=d->step;break;case RIGHT:x+=d->step;break;case UP:y-=d->step;break;case DOWN:y+=d->step;break;case NEXT:d->selected=(i+1)%ICON_COUNT;return;case PREVIOUS:d->selected=(i+ICON_COUNT-1)%ICON_COUNT;return;case SAVE:case SETTINGS:case CLOSE_SETTINGS:case CHECK_UPDATES:case NOTES:case REQUEST_UPDATE:case CANCEL_UPDATE:case MOROS:case MOROS_FAVORITE:case MOROS_IMPORT:case MOROS_DETAILS:case APPEARANCE_APPLY:case FILES:case FILE_DELETE:return;case STEP:d->step=d->step==1?16:1;return;case RESET:d->selected=0;d->step=1;d->drag=-1;default_layout(d);return;}desktop_place(d,i,x,y);}

static int hit(const struct desktop*d,int i){return d->mx>=d->icons[i].x&&d->mx<d->icons[i].x+desktop_icon_w(d)&&d->my>=d->icons[i].y&&d->my<d->icons[i].y+desktop_icon_h(d);}
void desktop_mouse(struct desktop*d,int dx,int dy,unsigned buttons){d->mouse_visible=1;d->mx=clamp(d->mx+clamp(dx,-32768,32768),0,d->w-1);d->my=clamp(d->my+clamp(dy,-32768,32768),0,d->h-1);
 if(d->files.open){if((buttons&1)&&!(d->buttons&1))fm_click(&d->files,d->w,d->h,d->mx,d->my);d->buttons=buttons;return;}
 if(d->appearance_open){
  if((buttons&1)&&!(d->buttons&1)){
   int x,y,w,h;desktop_appearance_bounds(d,&x,&y,&w,&h);int px=d->mx-x,py=d->my-y;
   if(py>=h-40&&py<h-10){if(px>=12&&px<112)appearance_action(d,APPEARANCE_APPLY);else if(px>=122&&px<222){if(d->appearance_confirm)appearance_finish(d,0);else appearance_action(d,MOROS_IMPORT);}else if(px>=w-112&&px<w-12)appearance_action(d,CLOSE_SETTINGS);}
   else if(!d->appearance_confirm&&px>=12&&px<w-12&&py>=48&&py<48+7*36){d->appearance_row=(unsigned)(py-48)/36;if(px>=w-94)appearance_action(d,STEP);else appearance_action(d,px<w/2?LEFT:RIGHT);}
  }d->buttons=buttons;return;
 }
 if(d->moros_open){if((buttons&1)&&!(d->buttons&1)&&moros_ui_click(&d->moros,d->w,d->h,d->mx,d->my,0,0))d->moros_open=0;d->buttons=buttons;return;}
 if((buttons&1)&&!(d->buttons&1)&&d->my<TOP_H&&d->mx>=d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W-104&&d->mx<d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W){desktop_action(d,MOROS);d->buttons=buttons;return;}
if((buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-SETTINGS_BUTTON_W&&d->my<TOP_H){desktop_action(d,SETTINGS);d->buttons=buttons;return;}
 if((buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W&&d->mx<d->w-SETTINGS_BUTTON_W&&d->my<TOP_H){desktop_action(d,NOTES);d->buttons=buttons;return;}
 if(!d->notes_open&&!d->settings_open&&(buttons&1)&&!(d->buttons&1)&&d->my>=56&&d->my<56+desktop_icon_h(d)&&d->mx>=d->w-36-2*desktop_icon_w(d)&&d->mx<d->w-36-desktop_icon_w(d)){desktop_action(d,FILES);d->buttons=buttons;return;}
 if(d->notes_open){d->drag=-1;d->buttons=buttons;return;}
 if(!d->settings_open&&(buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-24-desktop_icon_w(d)&&d->mx<d->w-24&&d->my>=56&&d->my<56+desktop_icon_h(d)){desktop_action(d,MOROS);d->buttons=buttons;return;}
 if(d->settings_open){
  int x=(d->w-SETTINGS_W)/2,y=(d->h-SETTINGS_H)/2;
  if((buttons&1)&&!(d->buttons&1)){
   if(d->mx>=x+SETTINGS_W-32&&d->mx<x+SETTINGS_W&&d->my>=y&&d->my<y+32)desktop_action(d,CLOSE_SETTINGS);
   else if(d->mx>=x+SETTINGS_TAB_X&&d->mx<x+SETTINGS_TAB_X+SETTINGS_TAB_W*SETTINGS_PAGE_COUNT&&d->my>=y+SETTINGS_TAB_Y&&d->my<y+SETTINGS_TAB_Y+SETTINGS_TAB_H)d->settings_page=(unsigned)(d->mx-x-SETTINGS_TAB_X)/SETTINGS_TAB_W;
   else if(d->settings_page==SETTINGS_UPDATES&&d->mx>=x+20&&d->mx<x+20+SETTINGS_CHECK_W&&d->my>=y+SETTINGS_CHECK_Y&&d->my<y+SETTINGS_CHECK_Y+SETTINGS_CHECK_H)desktop_action(d,CHECK_UPDATES);
   else if(d->settings_page==SETTINGS_DESKTOP&&d->mx>=x+20&&d->mx<x+20+SETTINGS_STEP_W&&d->my>=y+SETTINGS_STEP_Y&&d->my<y+SETTINGS_STEP_Y+28)desktop_action(d,STEP);
   else if(d->settings_page==SETTINGS_DESKTOP&&d->mx>=x+20&&d->mx<x+300&&d->my>=y+214&&d->my<y+248)appearance_open(d);
  }
  d->drag=-1;d->buttons=buttons;return;
 }
 if((buttons&1)&&!(d->buttons&1)){int i=d->selected;if(!hit(d,i)){for(i=ICON_COUNT-1;i>=0;i--)if(hit(d,i))break;}d->drag=i;if(i>=0){d->selected=i;d->grab_x=d->mx-d->icons[i].x;d->grab_y=d->my-d->icons[i].y;}}if((buttons&1)&&d->drag>=0)desktop_place(d,d->drag,d->mx-d->grab_x,d->my-d->grab_y);if(!(buttons&1))d->drag=-1;d->buttons=buttons;}
