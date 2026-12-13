#include "desktop.h"
static int clamp(int x,int lo,int hi){ if(hi<lo)hi=lo; return x<lo?lo:x>hi?hi:x; }
static void project(struct desktop*d,int i){d->icons[i].x=clamp(d->preferred[i].x,0,d->w-ICON_W);d->icons[i].y=clamp(d->preferred[i].y,TOP_H,d->h-BOTTOM_H-ICON_H);}
void desktop_place(struct desktop*d,int i,int x,int y){if(i<0||i>=ICON_COUNT)return;d->preferred[i].x=clamp(x,0,d->w-ICON_W);d->preferred[i].y=clamp(y,TOP_H,d->h-BOTTOM_H-ICON_H);project(d,i);}
void desktop_resize(struct desktop*d,int w,int h){if(w<640||h<480||w>16384||h>16384)return;d->w=w;d->h=h;for(int i=0;i<ICON_COUNT;i++)project(d,i);d->mx=clamp(d->mx,0,w-1);d->my=clamp(d->my,0,h-1);d->drag=-1;}
static void default_layout(struct desktop*d){int rows=(d->h-TOP_H-BOTTOM_H-16)/(ICON_H+12);if(rows<1)rows=1;for(int i=0;i<ICON_COUNT;i++)desktop_place(d,i,24+(i/rows)*(ICON_W+12),TOP_H+16+(i%rows)*(ICON_H+12));}
void desktop_init(struct desktop*d,int w,int h){moros_ui_init(&d->moros);d->moros_open=0;d->w=w;d->h=h;d->selected=0;d->step=1;d->mx=w/2;d->my=h/2;d->drag=-1;d->grab_x=d->grab_y=0;d->buttons=d->mouse_visible=d->settings_open=0;d->update_check_result=UPDATE_IDLE;d->update_check_pending=d->update_request_pending=d->update_request_result=0;for(unsigned i=0;i<32;i++)d->offline.manifest_digest[i]=0;d->offline.status=OFFLINE_UNCHECKED;d->offline.version.major=d->offline.version.minor=d->offline.version.patch=0;d->settings_page=SETTINGS_UPDATES;d->notes_open=d->notes_storage=d->note.length=0;d->notes_status=NOTE_EMPTY;for(unsigned i=0;i<=NOTE_CAPACITY;i++)d->note.text[i]=0;unsigned char*hbytes=(unsigned char*)&d->hardware;for(unsigned i=0;i<sizeof d->hardware;i++)hbytes[i]=0;default_layout(d);}
int desktop_note_char(struct desktop*d,unsigned char c){
 if(!d->notes_open)return 0;
 if(c==8){if(!d->note.length)return 0;d->note.text[--d->note.length]=0;}
 else{if((c!='\n'&&(c<32||c>126))||d->note.length>=NOTE_CAPACITY)return 0;d->note.text[d->note.length++]=(char)c;d->note.text[d->note.length]=0;}
 d->notes_status=d->notes_storage?NOTE_DIRTY:NOTE_VOLATILE;return 1;
}
void desktop_action(struct desktop*d,enum action a){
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
  return;
 }
 int i=d->selected,x=d->icons[i].x,y=d->icons[i].y;switch(a){case LEFT:x-=d->step;break;case RIGHT:x+=d->step;break;case UP:y-=d->step;break;case DOWN:y+=d->step;break;case NEXT:d->selected=(i+1)%ICON_COUNT;return;case PREVIOUS:d->selected=(i+ICON_COUNT-1)%ICON_COUNT;return;case SAVE:case SETTINGS:case CLOSE_SETTINGS:case CHECK_UPDATES:case NOTES:case REQUEST_UPDATE:case CANCEL_UPDATE:case MOROS:case MOROS_FAVORITE:case MOROS_IMPORT:case MOROS_DETAILS:return;case STEP:d->step=d->step==1?16:1;return;case RESET:d->selected=0;d->step=1;d->drag=-1;default_layout(d);return;}desktop_place(d,i,x,y);}

static int hit(const struct desktop*d,int i){return d->mx>=d->icons[i].x&&d->mx<d->icons[i].x+ICON_W&&d->my>=d->icons[i].y&&d->my<d->icons[i].y+ICON_H;}
void desktop_mouse(struct desktop*d,int dx,int dy,unsigned buttons){d->mouse_visible=1;d->mx=clamp(d->mx+clamp(dx,-32768,32768),0,d->w-1);d->my=clamp(d->my+clamp(dy,-32768,32768),0,d->h-1);
 if(d->moros_open){if((buttons&1)&&!(d->buttons&1)&&moros_ui_click(&d->moros,d->w,d->h,d->mx,d->my,0,0))d->moros_open=0;d->buttons=buttons;return;}
 if((buttons&1)&&!(d->buttons&1)&&d->my<TOP_H&&d->mx>=d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W-104&&d->mx<d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W){desktop_action(d,MOROS);d->buttons=buttons;return;}
if((buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-SETTINGS_BUTTON_W&&d->my<TOP_H){desktop_action(d,SETTINGS);d->buttons=buttons;return;}
 if((buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-SETTINGS_BUTTON_W-NOTES_BUTTON_W&&d->mx<d->w-SETTINGS_BUTTON_W&&d->my<TOP_H){desktop_action(d,NOTES);d->buttons=buttons;return;}
 if(d->notes_open){d->drag=-1;d->buttons=buttons;return;}
 if(!d->settings_open&&(buttons&1)&&!(d->buttons&1)&&d->mx>=d->w-136&&d->mx<d->w-24&&d->my>=56&&d->my<138){desktop_action(d,MOROS);d->buttons=buttons;return;}
 if(d->settings_open){
  int x=(d->w-SETTINGS_W)/2,y=(d->h-SETTINGS_H)/2;
  if((buttons&1)&&!(d->buttons&1)){
   if(d->mx>=x+SETTINGS_W-32&&d->mx<x+SETTINGS_W&&d->my>=y&&d->my<y+32)desktop_action(d,CLOSE_SETTINGS);
   else if(d->mx>=x+SETTINGS_TAB_X&&d->mx<x+SETTINGS_TAB_X+SETTINGS_TAB_W*SETTINGS_PAGE_COUNT&&d->my>=y+SETTINGS_TAB_Y&&d->my<y+SETTINGS_TAB_Y+SETTINGS_TAB_H)d->settings_page=(unsigned)(d->mx-x-SETTINGS_TAB_X)/SETTINGS_TAB_W;
   else if(d->settings_page==SETTINGS_UPDATES&&d->mx>=x+20&&d->mx<x+20+SETTINGS_CHECK_W&&d->my>=y+SETTINGS_CHECK_Y&&d->my<y+SETTINGS_CHECK_Y+SETTINGS_CHECK_H)desktop_action(d,CHECK_UPDATES);
   else if(d->settings_page==SETTINGS_DESKTOP&&d->mx>=x+20&&d->mx<x+20+SETTINGS_STEP_W&&d->my>=y+SETTINGS_STEP_Y&&d->my<y+SETTINGS_STEP_Y+28)desktop_action(d,STEP);
  }
  d->drag=-1;d->buttons=buttons;return;
 }
 if((buttons&1)&&!(d->buttons&1)){int i=d->selected;if(!hit(d,i)){for(i=ICON_COUNT-1;i>=0;i--)if(hit(d,i))break;}d->drag=i;if(i>=0){d->selected=i;d->grab_x=d->mx-d->icons[i].x;d->grab_y=d->my-d->icons[i].y;}}if((buttons&1)&&d->drag>=0)desktop_place(d,d->drag,d->mx-d->grab_x,d->my-d->grab_y);if(!(buttons&1))d->drag=-1;d->buttons=buttons;}
