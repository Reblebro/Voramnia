#include "graphics.h"
#include "../build/owner_icons.h"
/* Original 5x7 uppercase glyphs, one 5-bit row per byte. */
static const uint8_t letters[36][7]={
{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14}};
static const struct boot_info* fb;
static int cx0,cy0,cx1,cy1;
static uint64_t writes;
uint64_t graphics_writes(void){return writes;}
static uint32_t chan(uint32_t v,uint32_t m){unsigned s=0;while(!(m&1)){m>>=1;s++;}return (uint32_t)(((uint64_t)v*m+127)/255)<<s;}
static uint32_t pixel(uint32_t c){uint32_t r=c>>16&255,g=c>>8&255,b=c&255;if(fb->format==0)return r|(g<<8)|(b<<16);if(fb->format==1)return c;return chan(r,fb->red)|chan(g,fb->green)|chan(b,fb->blue);}
static void rect(int x,int y,int w,int h,uint32_t c){if(x<cx0){w+=x-cx0;x=cx0;}if(y<cy0){h+=y-cy0;y=cy0;}if(x+w>cx1)w=cx1-x;if(y+h>cy1)h=cy1-y;if(w<=0||h<=0)return;writes+=(uint64_t)w*h;uint32_t p=pixel(c);volatile uint32_t*base=(volatile uint32_t*)(uintptr_t)fb->framebuffer;for(int j=0;j<h;j++){volatile uint32_t*q=base+(size_t)(y+j)*fb->stride+x;for(int i=0;i<w;i++)q[i]=p;}}
static int moros_visible(int x,int y,int w,int h){return x<cx1&&y<cy1&&x+w>cx0&&y+h>cy0;}
static void moros_row(int x,int y,const uint32_t*p,int n){
 if(y<cy0||y>=cy1)return;
 if(x<cx0){int skip=cx0-x;if(skip>=n)return;p+=skip;n-=skip;x=cx0;}
 if(x+n>cx1)n=cx1-x;
 if(n<=0)return;
 volatile uint32_t*q=(volatile uint32_t*)(uintptr_t)fb->framebuffer+(size_t)y*fb->stride+x;
 writes+=(uint64_t)n;
 if(fb->format==1)for(int i=0;i<n;i++)q[i]=p[i]&0xffffffu;
 else for(int i=0;i<n;i++)q[i]=pixel(p[i]);
}
static void text(int x,int y,const char*s,int z,uint32_t c){for(;*s;s++,x+=6*z){int k=*s>='A'&&*s<='Z'?*s-'A':*s>='0'&&*s<='9'?*s-'0'+26:-1;if(k>=0){for(int j=0;j<7;j++)for(int i=0;i<5;i++)if(letters[k][j]&(16>>i))rect(x+i*z,y+j*z,z,z,c);}else if(*s=='.')rect(x+2*z,y+6*z,z,z,c);else if(*s==','){rect(x+2*z,y+5*z,z,2*z,c);rect(x+z,y+6*z,z,z,c);}else if(*s=='-')rect(x+z,y+3*z,3*z,z,c);else if(*s==':'){rect(x+2*z,y+2*z,z,z,c);rect(x+2*z,y+5*z,z,z,c);}else if(*s=='/')for(int i=0;i<5;i++)rect(x+(4-i)*z,y+(i+1)*z,z,z,c);}}
static void number(int x,int y,unsigned n,uint32_t c){char s[12];int i=0;do{s[i++]=(char)('0'+n%10);n/=10;}while(n);for(int j=0;j<i/2;j++){char t=s[j];s[j]=s[i-j-1];s[i-j-1]=t;}s[i]=0;text(x,y,s,2,c);}
/* All three assets have a 64x64 original; preserve exact pixels at size 64.
 * Fixed-point bilinear resampling and clipped row output, no allocation. */
static uint32_t blend_icon(uint32_t v,uint32_t bg){
 unsigned a=v>>24;uint32_t out=0;
 for(unsigned shift=0;shift<=16;shift+=8)
  out|=((((v>>shift)&255u)*a+((bg>>shift)&255u)*(255u-a)+127u)/255u)<<shift;
 return out;
}
static uint32_t interp_icon(uint32_t a,uint32_t b,unsigned t){
 uint32_t out=0;
 for(unsigned shift=0;shift<=16;shift+=8)
  out|=((((a>>shift)&255u)*(256u-t)+((b>>shift)&255u)*t+128u)>>8)<<shift;
 return out;
}
static void owner_icon_draw(int x,int y,int size,const uint32_t*data,uint32_t bg){
 if(size<1||size>128||!moros_visible(x,y,size,size))return;
 uint32_t row[128];
 for(int j=0;j<size;j++){
  if(y+j<cy0||y+j>=cy1)continue;
  unsigned py=(unsigned)j*63u*256u/(unsigned)(size>1?size-1:1),iy=py>>8,ny=iy<63?iy+1:iy;
  for(int i=0;i<size;i++){
   unsigned px=(unsigned)i*63u*256u/(unsigned)(size>1?size-1:1),ix=px>>8,nx=ix<63?ix+1:ix;
   uint32_t a=interp_icon(blend_icon(data[iy*64+ix],bg),blend_icon(data[iy*64+nx],bg),px&255u);
   uint32_t b=interp_icon(blend_icon(data[ny*64+ix],bg),blend_icon(data[ny*64+nx],bg),px&255u);
   row[i]=interp_icon(a,b,py&255u);
  }
  moros_row(x,y+j,row,size);
 }
}
static vora_appearance desktop_visual(const struct desktop*d){return d->appearance_open?d->appearance_draft:d->appearance;}
static const vora_palette*desktop_palette(const struct desktop*d){return &vora_palettes[desktop_visual(d).palette];}
static const char*names[ICON_COUNT]={"NAROTH","AETHER","NEXIO","PARALLAX","SCALE"};
static const uint32_t colors[ICON_COUNT]={0xa78bfa,0x57c5e8,0x70e0b1,0xf1ad69,0xded8f5};
static void icon_draw(const struct desktop*d,int i){
 int x=d->icons[i].x,y=d->icons[i].y,sel=i==d->selected;
 int w=desktop_icon_w(d),h=desktop_icon_h(d);vora_appearance a=desktop_visual(d);const vora_palette*p=desktop_palette(d);
 uint32_t bg=sel?p->edge:p->panel,c=colors[i];
 if(!a.tile||sel){rect(x,y,w,h,bg);rect(x,y,w,2,sel?p->accent:p->edge);}else bg=p->bg;
 int size=(int)a.icon_size,ix=x+(w-size)/2;
 if(i==0||i==1)owner_icon_draw(ix,y+2,size,i==0?owner_naroth:owner_aether,bg);
 else {rect(ix,y+2,size,size,p->panel);rect(ix+4,y+6,size-8,size-8,c);rect(ix+8,y+10,size-16,size-16,bg);char letter[2]={names[i][0],0};text(ix+size/2-5,y+size/2-5,letter,2,c);}
 if(a.labels)text(x+8,y+size+4,names[i],a.text_scale,p->ink);
}
static void moros_tile_draw(const struct desktop*d){
 vora_appearance a=desktop_visual(d);const vora_palette*p=desktop_palette(d);
 int w=desktop_icon_w(d),h=desktop_icon_h(d),x=d->w-24-w,y=56,size=(int)a.icon_size;
 if(!a.tile)rect(x,y,w,h,p->panel);
 owner_icon_draw(x+(w-size)/2,y+2,size,owner_moros,a.tile?p->bg:p->panel);
 if(a.labels)text(x+8,y+size+4,"MOROS",a.text_scale,p->ink);
}
/* Deterministic, clipped procedural wallpaper; no assets or animation required. */
static uint32_t star_hash(uint32_t n){n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;return n^(n>>16);}
static void wallpaper(const struct desktop*d){
 int w=d->w,h=d->h;vora_appearance a=desktop_visual(d);const vora_palette*p=desktop_palette(d);
 if(a.wallpaper==1){rect(0,0,w,h,p->bg);return;}
 for(int y=cy0;y<cy1;y++){unsigned t=(unsigned)y*(a.wallpaper==3?190u:48u)/(unsigned)h;rect(0,y,w,1,interp_icon(p->bg,p->panel,t));}
 if(a.wallpaper==2){for(int x=0;x<w;x+=48)rect(x,0,1,h,p->edge);for(int y=0;y<h;y+=48)rect(0,y,w,1,p->edge);return;}
 if(a.wallpaper==3)return;
 for(unsigned i=0;i<840;i++){
  uint32_t a=star_hash(i+31),b=star_hash(i+1901);
  int x=(int)(a%(unsigned)w),y=(int)(b%(unsigned)h);
  if(i<520){int spread=h/3;int offset=(int)(b%(unsigned)spread)-spread/2;y=h/3+x*h/(3*w)+offset;rect(x,y,1,1,(i%5==0)?0x34314e:0x181d36);}
  else {uint32_t c=i%17==0?0xa4b5d6:i%4==0?0x52658b:0x303b58;rect(x,y,1,1,c);if(i%53==0){rect(x-1,y,3,1,0x52658b);rect(x,y-1,1,3,0x52658b);rect(x,y,1,1,0xc0cbe0);}}
 }
}
static void settings_draw(const struct desktop*d){
 const vora_palette*p=desktop_palette(d);
 int x=(d->w-SETTINGS_W)/2,y=(d->h-SETTINGS_H)/2;
 rect(x,y,SETTINGS_W,SETTINGS_H,p->bar);rect(x,y,SETTINGS_W,1,p->edge);
 rect(x,y,SETTINGS_W,32,0x1b2438);text(x+12,y+9,"SETTINGS",2,0xe5e8f6);
 rect(x+SETTINGS_W-32,y,32,32,0x303b58);text(x+SETTINGS_W-21,y+9,"X",2,0xffffff);
 const char* tabs[SETTINGS_PAGE_COUNT]={"UPDATES","DESKTOP","APPLICATIONS","HARDWARE"};
 for(unsigned i=0;i<SETTINGS_PAGE_COUNT;i++){
  int tx=x+SETTINGS_TAB_X+(int)i*SETTINGS_TAB_W;
  rect(tx,y+SETTINGS_TAB_Y,SETTINGS_TAB_W-4,SETTINGS_TAB_H,i==d->settings_page?0x394765:0x1b2438);
  text(tx+8,y+SETTINGS_TAB_Y+8,tabs[i],1,0xe5e8f6);
 }
 if(d->settings_page==SETTINGS_DESKTOP){
  text(x+20,y+80,"DESKTOP CONTROL",2,0xe5e8f6);
  text(x+20,y+108,"EXACT PIXEL PLACEMENT / NO FORCED GRID",1,0xbfc4d9);
  rect(x+20,y+SETTINGS_STEP_Y,SETTINGS_STEP_W,28,0x303b58);
  text(x+28,y+SETTINGS_STEP_Y+7,d->step==1?"MOVE STEP: 1 PIXEL":"MOVE STEP: 16 PIXELS",2,0xe5e8f6);
  text(x+20,y+180,"SPACE OR CLICK TO CHANGE KEYBOARD MOVE STEP",1,0xbfc4d9);
  text(x+20,y+198,"F2 SAVES LAYOUT AND STEP IF STORAGE IS READY",1,0xbfc4d9);
  rect(x+20,y+214,280,34,p->edge);text(x+32,y+224,"APPEARANCE STUDIO / DOWN",2,p->ink);
 }else if(d->settings_page==SETTINGS_APPS){
  text(x+20,y+80,"APPLICATION COMPATIBILITY",2,0xe5e8f6);
  text(x+20,y+116,"LINUX ELF64: STATIC LOAD PLAN PREFLIGHT",1,0xbfc4d9);
  text(x+20,y+138,"WINDOWS PE64: STATIC LOAD PLAN PREFLIGHT",1,0xbfc4d9);
  text(x+20,y+158,"ANDROID APK / IOS IPA: PACKAGE MARKERS ONLY",1,0xbfc4d9);
  text(x+20,y+178,"XAPK / SPLIT PACKAGES: NOT IMPLEMENTED",1,0xbfc4d9);
  text(x+20,y+200,"EXTERNAL APPLICATION EXECUTION: NOT AVAILABLE",1,0xe5e8f6);
  text(x+20,y+220,"NO FILE BROWSER OR IMPORT SERVICE IN THIS BUILD",1,0xbfc4d9);
 }else if(d->settings_page==SETTINGS_HARDWARE){
  const struct hardware_report*r=&d->hardware;
  text(x+20,y+78,"HARDWARE DIAGNOSTICS",2,0xe5e8f6);
  if(!r->valid){text(x+20,y+108,"HARDWARE REPORT NOT COLLECTED",1,0xbfc4d9);}
  else{
   text(x+20,y+104,"FRAMEBUFFER",1,0xbfc4d9);number(x+120,y+100,(unsigned)d->w,0xe5e8f6);text(x+190,y+104,"X",1,0xbfc4d9);number(x+208,y+100,(unsigned)d->h,0xe5e8f6);
   text(x+20,y+124,"ALLOCATABLE FREE MIB",1,0xbfc4d9);number(x+170,y+120,r->ram_mib,0xe5e8f6);
   text(x+20,y+144,"PCI ENUMERATED",1,0xbfc4d9);number(x+140,y+140,r->pci_count,0xe5e8f6);text(x+200,y+144,"OF",1,0xbfc4d9);number(x+225,y+140,r->pci_total,0xe5e8f6);
   text(x+20,y+164,"NVME",1,0xbfc4d9);number(x+70,y+160,r->nvme,0xe5e8f6);
   text(x+150,y+164,"SATA",1,0xbfc4d9);number(x+200,y+160,r->sata,0xe5e8f6);
   text(x+280,y+164,"USB",1,0xbfc4d9);number(x+330,y+160,r->usb,0xe5e8f6);
   text(x+20,y+184,"NETWORK",1,0xbfc4d9);number(x+80,y+180,r->network,0xe5e8f6);
   text(x+150,y+184,"DISPLAY",1,0xbfc4d9);number(x+210,y+180,r->display,0xe5e8f6);
   text(x+20,y+204,r->paging?"OWN PAGING: YES":"OWN PAGING: NO",1,0xbfc4d9);
   text(x+235,y+204,r->acpi?"ACPI ROOT: YES":"ACPI ROOT: NO",1,0xbfc4d9);
   text(x+20,y+218,r->ps2_advertised?"8042 FIRMWARE: YES":"8042 FIRMWARE: NO",1,0xbfc4d9);
   text(x+235,y+218,r->mouse_ready?"PS2 MOUSE: READY":"PS2 MOUSE: UNAVAILABLE",1,0xbfc4d9);
   text(x+20,y+232,r->layout_storage?"VM LAYOUT STORAGE: READY":"WRITABLE STORAGE: UNAVAILABLE",1,0xbfc4d9);
   text(x+20,y+246,"DEVICE COUNTS DO NOT INDICATE DRIVER SUPPORT",1,0x80d9c0);
  }
 }else{
  text(x+20,y+80,"UPDATE POLICY",2,0xbfc4d9);
  text(x+20,y+100,"MANUAL ONLY",2,0x80d9c0);
  #ifdef VORAMNIA_VM_STORAGE
  text(x+20,y+128,"INSTALLED BUILD: OWNER PREVIEW 20 VM",1,0xe5e8f6);
#else
  text(x+20,y+128,"HARDWARE PREVIEW 20: STORAGE DISABLED",1,0xe5e8f6);
#endif
  text(x+20,y+144,"AUTOMATIC CHECKS / DOWNLOADS / INSTALLS: OFF",1,0xbfc4d9);
  text(x+20,y+160,"OFFLINE VM PACKAGE CHECK / NO NETWORK SERVICE",1,0xbfc4d9);
  text(x+20,y+176,"DOWNLOAD / INSTALL / ROLLBACK: NOT AVAILABLE",1,0xbfc4d9);
  if(d->update_check_result!=UPDATE_IDLE&&d->offline.status>=OFFLINE_WRONG_ARCH){
   char label[48]="CANDIDATE: ";unsigned pos=11;
   uint32_t parts[3]={d->offline.version.major,d->offline.version.minor,d->offline.version.patch};
   for(unsigned j=0;j<3;j++){
    char digits[10];unsigned n=0;uint32_t v=parts[j];
    do{digits[n++]=(char)('0'+v%10);v/=10;}while(v);
    while(n)label[pos++]=digits[--n];
    if(j<2)label[pos++]='.';
   }
   label[pos]=0;text(x+20,y+188,label,1,0xbfc4d9);
  }
  rect(x+20,y+SETTINGS_CHECK_Y,SETTINGS_CHECK_W,SETTINGS_CHECK_H,0x303b58);
  text(x+28,y+SETTINGS_CHECK_Y+7,"CHECK UPDATES",2,0xe5e8f6);
    const char*result="F4 CHECK";
  if(d->update_check_result!=UPDATE_IDLE){
   switch(d->offline.status){
   case OFFLINE_IO_ERROR:result="PACKAGE READ ERROR";break;
   case OFFLINE_INVALID:result="INVALID PACKAGE METADATA";break;
   case OFFLINE_WRONG_ARCH:result="INCOMPATIBLE ARCHITECTURE";break;
   case OFFLINE_NOT_NEWER:result="PACKAGE NOT NEWER THAN 0.0.20";break;
   case OFFLINE_BAD_DIGEST:result="PACKAGE DIGEST MISMATCH";break;
   case OFFLINE_UNAUTHENTICATED:result="DIGEST MATCH / HOST SIGNATURE CHECK REQUIRED";break;
   default:result="NO LOCAL PACKAGE / NETWORK UNAVAILABLE";break;
   }
  }
  text(x+20,y+238,result,1,0xbfc4d9);
  text(x+20,y+249,d->update_request_result==1?"REQUEST SAVED - HOST REVIEW REQUIRED":d->update_request_result==2?"REQUEST CANCELLED":d->update_request_result==3?"REQUEST WRITE FAILED":"F6 REQUEST HOST REVIEW / F7 CANCEL",1,0x80d9c0);
 }
 text(x+20,y+260,"TAB SWITCH PAGE / ESC CLOSE",1,0xbfc4d9);
}
static void fm_label(int x,int y,const char*s,unsigned max,uint32_t color){
 char b[80];unsigned i=0;if(max>79)max=79;for(;i<max&&s[i];i++){unsigned char c=(unsigned char)s[i];b[i]=(char)(c>='a'&&c<='z'?c-32:c);}b[i]=0;text(x,y,b,1,color);
}
static void file_size(int x,int y,uint64_t n,uint32_t color){char s[21];unsigned i=20;s[i]=0;do{s[--i]=(char)('0'+n%10);n/=10;}while(n);text(x,y,s+i,1,color);}
static void files_draw(const struct desktop*d){
 const file_manager*f=&d->files;const vora_palette*p=desktop_palette(d);int x,y,w,h;fm_bounds(d->w,d->h,&x,&y,&w,&h);
 rect(x,y,w,h,p->bar);rect(x,y,w,2,p->accent);text(x+14,y+10,"VORAMNIA FILES",2,p->ink);
 rect(x+w-32,y,32,32,p->edge);text(x+w-21,y+10,"X",2,p->ink);
 if(!fm_mounted(f))text(x+16,y+48,"NO MOUNTED FILE VOLUME / STORAGE UNAVAILABLE",1,p->ink);
 else {text(x+16,y+43,"LOCATION:",1,p->dim);fm_entry parent;fm_label(x+82,y+43,fm_info(f,f->parent,&parent)?parent.name:"ROOT",48,p->ink);
  text(x+w-202,y+43,fm_dirty(f)?"UNSAVED / F2 SAVE":"FILE VOLUME READY",1,p->ink);}
 if(f->mode==FM_LIST){
  rect(x+12,y+62,w-24,18,p->panel);text(x+22,y+68,"NAME",1,p->dim);text(x+w-140,y+68,"SIZE / TYPE",1,p->dim);
  int top=fm_list_y(f);
  if(fm_clipboard_enabled(f)){const char*labels[]={"COPY F6","CUT F7","PASTE F8"};for(unsigned j=0;j<3;j++){rect(x+12+(int)j*100,y+82,96,28,p->edge);text(x+20+(int)j*100,y+92,labels[j],1,p->ink);}unsigned clip=fm_clipboard_mode(f);text(x+324,y+92,clip==1?"FILE COPIED":clip==2?"ENTRY CUT":"CLIPBOARD EMPTY",1,p->dim);}
  unsigned rows=(unsigned)(h-65-top)/24,first=rows?f->selected/rows*rows:0;
  for(unsigned i=0;i<rows;i++){unsigned id=fm_child(f,f->parent,first+i);fm_entry entry;if(!fm_info(f,id,&entry))break;const fm_entry*e=&entry;int yy=y+top+(int)i*24;
   if(first+i==f->selected)rect(x+12,yy,w-24,22,p->edge);
   rect(x+20,yy+5,12,12,e->kind==VF_DIRECTORY?p->accent:p->dim);
   fm_label(x+44,yy+8,e->name,48,p->ink);if(e->kind==VF_DIRECTORY)text(x+w-140,yy+8,"FOLDER",1,p->ink);else file_size(x+w-140,yy+8,e->length,p->ink);
  }
 }else if(f->mode==FM_EDIT){
  text(x+16,y+65,"TEXT EDITOR / F2 SAVE",1,p->accent);rect(x+12,y+82,w-24,h-150,p->panel);
  unsigned cols=(unsigned)(w-48)/6,rows=(unsigned)(h-166)/14,start=0,line=0,col=0;
  for(unsigned i=0;i<f->length;i++){if(f->input[i]=='\n'||++col>=cols){line++;col=0;if(line>=rows){while(start<i&&f->input[start]!='\n'&&start%cols!=cols-1)start++;if(start<i)start++;}}}
  col=line=0;for(unsigned i=start;i<f->length&&line<rows;i++){unsigned char ch=(unsigned char)f->input[i];if(ch=='\n'){line++;col=0;continue;}char a[2]={(char)ch,0};fm_label(x+24+(int)col*6,y+94+(int)line*14,a,1,p->ink);if(++col>=cols){line++;col=0;}}
 }else{
  const char*msg=f->mode==FM_NEW_FILE?"NEW TEXT FILE":f->mode==FM_NEW_DIR?"NEW FOLDER":f->mode==FM_RENAME?"RENAME ENTRY":f->mode==FM_DELETE?"DELETE SELECTED ENTRY?":f->mode==FM_PASTE_NAME?"PASTE AS":"DISCARD UNSAVED TEXT EDIT?";
  text(x+16,y+90,msg,2,p->ink);
  if(f->mode==FM_NEW_FILE||f->mode==FM_NEW_DIR||f->mode==FM_RENAME||f->mode==FM_PASTE_NAME){rect(x+16,y+120,w-32,30,p->panel);fm_label(x+24,y+132,f->input,47,p->ink);}
  if(f->mode==FM_DELETE)text(x+16,y+130,"NONEMPTY FOLDERS CANNOT BE DELETED",1,p->dim);
 }
 const char*status=f->status==1?"SAVED TO FILE VOLUME":f->status==2?"INVALID NAME / FULL VOLUME / NONEMPTY FOLDER":f->status==3?"STORAGE UNAVAILABLE OR SAVE FAILED":f->status==4?"BINARY FILE / TEXT EDITOR UNAVAILABLE":f->status==5?"FILE TOO LARGE FOR TEXT EDITOR":f->status==6?"SAVE PENDING CHANGES FIRST":f->status==7?"NO VALID FILE OR CLIPBOARD ENTRY":f->mode==FM_EDIT&&f->changed?"UNSAVED TEXT EDIT":"";
 text(x+12,y+h-57,status,1,p->ink);
 int by=y+h-40;
 if(f->mode==FM_LIST){const char*buttons[]={"NEW F9","FOLDER F10","RENAME F11","DELETE","SAVE F2","BACK"};int bw=(w-24)/6;for(int i=0;i<6;i++){rect(x+12+i*bw,by,bw-4,30,p->edge);text(x+18+i*bw,by+11,buttons[i],1,p->ink);}}
 else{rect(x+12,by,100,30,p->edge);text(x+22,by+11,f->mode==FM_EDIT?"SAVE F2":"CONFIRM",1,p->ink);rect(x+122,by,100,30,p->panel);text(x+132,by+11,"BACK / ESC",1,p->ink);}
}
static void appearance_draw(const struct desktop*d){
 int x,y,w,h;desktop_appearance_bounds(d,&x,&y,&w,&h);
 const vora_palette*p=desktop_palette(d);vora_appearance a=d->appearance_draft;
 rect(x,y,w,h,p->bar);rect(x,y,w,2,p->accent);
 text(x+14,y+12,d->appearance_confirm?"UNSAVED APPEARANCE":"VORAMNIA APPEARANCE STUDIO",2,p->ink);
 if(d->appearance_confirm){text(x+14,y+60,"APPLY YOUR CHANGES OR DISCARD THEM",2,p->ink);}
 else{
  const char*rows[]={"ENTIRE DESKTOP","PALETTE","WALLPAPER","ICON SIZE (PX)","ICON TILES","ICON LABELS","LABEL TYPE"};
  const char*walls[]={"DEEP SPACE","SOLID","BLUEPRINT GRID","GRADIENT"};
  for(unsigned i=0;i<7;i++){
   int yy=y+48+(int)i*36;rect(x+12,yy,w-24,32,i==d->appearance_row?p->edge:p->panel);
   text(x+22,yy+9,rows[i],2,p->ink);
   const char*v=i==0?(vora_appearance_match(a)<8?vora_preset_names[vora_appearance_match(a)]:"CUSTOM"):i==1?vora_preset_names[a.palette]:i==2?walls[a.wallpaper]:i==4?(a.tile?"BARE":"FRAMED"):i==5?(a.labels?"ON":"OFF"):i==6?(a.text_scale==2?"LARGE":"SMALL"):"";
   if(i==3)number(x+w/2,yy+9,a.icon_size,p->ink);else text(x+w/2,yy+9,v,1,p->ink);
   if(i)text(x+w-85,yy+12,d->appearance_locks&(1u<<i)?"LOCKED":"UNLOCKED",1,p->ink);
  }
 }
 const char*second=d->appearance_confirm?"DISCARD":"MIX";
 const char*third=d->appearance_confirm?"EDIT":"CLOSE";
 int by=y+h-40;
 rect(x+12,by,100,30,p->edge);text(x+24,by+9,"APPLY",2,p->ink);
 rect(x+122,by,100,30,p->panel);text(x+132,by+11,second,1,p->ink);
 rect(x+w-112,by,100,30,p->panel);text(x+w-100,by+9,third,2,p->ink);
 if(!d->appearance_confirm)text(x+238,by+12,"ARROWS / SPACE LOCK / F10 MIX",1,p->dim);
}
static void notes_draw(const struct desktop*d){
 int x=(d->w-NOTES_W)/2,y=(d->h-NOTES_H)/2;
 rect(x,y,NOTES_W,NOTES_H,0x111827);rect(x,y,NOTES_W,32,0x1b2438);text(x+12,y+9,"OWNER NOTES",2,0xe5e8f6);
 text(x+12,y+42,"F2 SAVE / F5 OR ESC CLOSE / 240 CHARACTERS",1,0xbfc4d9);
 rect(x+12,y+60,456,196,0x0b101c);
 unsigned row=0,col=0;
 for(unsigned i=0;i<d->note.length;i++){if(d->note.text[i]=='\n'){row++;col=0;}else if(++col==36){row++;col=0;}}
 unsigned first=row>=11?row-10:0;row=col=0;
 for(unsigned i=0;i<d->note.length;i++){
  char c=d->note.text[i];if(c=='\n'){row++;col=0;continue;}
  if(row>=first){char glyph[2]={c,0};text(x+20+(int)col*12,y+69+(int)(row-first)*16,glyph,2,0xe5e8f6);}
  if(++col==36){row++;col=0;}
 }
 rect(x+20+(int)col*12,y+69+(int)(row-first)*16,2,14,0x80d9c0);
 const char*status=d->notes_status==NOTE_SAVED?"SAVED":d->notes_status==NOTE_DIRTY?"UNSAVED":d->notes_status==NOTE_SAVE_FAILED?"SAVE FAILED":!d->notes_storage?"VOLATILE - NO STORAGE":"EMPTY";
 text(x+12,y+272,status,2,0xbfc4d9);
}
static void scene(const struct desktop*d){int w=d->w,h=d->h;const vora_palette*p=desktop_palette(d);wallpaper(d);rect(0,0,w,TOP_H,p->bar);rect(0,TOP_H-1,w,1,p->edge);text(16,12,"VORAMNIA SOVEREIGNTY",2,0xe8e5ff);rect(w-SETTINGS_BUTTON_W,4,SETTINGS_BUTTON_W-4,32,0x1b2438);text(w-SETTINGS_BUTTON_W+12,12,"SETTINGS",2,0xe5e8f6);rect(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W,4,NOTES_BUTTON_W-4,32,0x1b2438);text(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W+8,12,"NOTES",2,0xe5e8f6);rect(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W-104,4,100,32,0x292542);
 owner_icon_draw(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W-101,8,24,owner_moros,0x292542);text(w-SETTINGS_BUTTON_W-NOTES_BUTTON_W-72,14,"MOROS",1,0x80d9e9);
 /* Dedicated built-in launcher tile, separate from the five historical layout slots. */
 moros_tile_draw(d);
 {int iw=desktop_icon_w(d),ih=desktop_icon_h(d),fx=w-36-2*iw,fy=56;rect(fx,fy,iw,ih,p->panel);int s=(int)desktop_visual(d).icon_size;int ix=fx+(iw-s)/2;rect(ix,fy+8,s,12,p->accent);rect(ix,fy+18,s,s-18,p->edge);if(desktop_visual(d).labels)text(fx+8,fy+s+4,"FILES",desktop_visual(d).text_scale,p->ink);}
 for(int i=0;i<ICON_COUNT;i++){if(i!=d->selected)icon_draw(d,i);}icon_draw(d,d->selected);rect(0,h-BOTTOM_H,w,BOTTOM_H,0x101525);rect(0,h-BOTTOM_H,w,1,0x454065);text(12,h-25,"X:",2,0x9d9aba);number(38,h-25,d->icons[d->selected].x,0xffffff);text(100,h-25,"Y:",2,0x9d9aba);number(126,h-25,d->icons[d->selected].y,0xffffff);text(190,h-25,"STEP:",2,0x9d9aba);number(252,h-25,d->step,0xffffff);text(300,h-25,"TAB SELECT / ARROWS MOVE",1,0xbfc4d9);text(300,h-13,"SPACE STEP / HOME RESET / F2 SAVE",1,0xbfc4d9);if(d->settings_open)settings_draw(d);if(d->appearance_open)appearance_draw(d);if(d->files.open)files_draw(d);if(d->notes_open)notes_draw(d);if(d->moros_open){const moros_painter p={rect,text,moros_row,moros_visible};moros_ui_draw(&d->moros,w,h,&p);}if(d->mouse_visible){for(int j=0;j<15;j++){int n=j<10?j/2+2:2;rect(d->mx,d->my+j,n,1,0x101525);if(n>2)rect(d->mx+1,d->my+j,n-2,1,0xffffff);}}}
static void region(const struct desktop*d,int x,int y,int w,int h){cx0=x<0?0:x;cy0=y<0?0:y;cx1=x+w>d->w?d->w:x+w;cy1=y+h>d->h?d->h:y+h;if(cx0<cx1&&cy0<cy1)scene(d);}
void draw_desktop(const struct boot_info*b,const struct desktop*d){fb=b;writes=0;region(d,0,0,d->w,d->h);}
void redraw_desktop(const struct boot_info*b,const struct desktop*old,const struct desktop*d){if(old->w!=d->w||old->h!=d->h||old->appearance_revision!=d->appearance_revision){draw_desktop(b,d);return;}fb=b;writes=0;if(old->files.open!=d->files.open||(d->files.open&&old->files.revision!=d->files.revision)){int x,y,w,h;fm_bounds(d->w,d->h,&x,&y,&w,&h);region(d,x,y,w,h);}if(old->moros_open!=d->moros_open||(d->moros_open&&old->moros.revision!=d->moros.revision)){moros_damage_rect damage[2];if(old->moros_open&&d->moros_open&&moros_ui_selection_damage(&old->moros,&d->moros,d->w,d->h,damage)==2){for(unsigned k=0;k<2;k++)region(d,damage[k].x,damage[k].y,damage[k].w,damage[k].h);}else{int x,y,w,h,ox,oy,ow,oh;moros_ui_bounds(&d->moros,d->w,d->h,&x,&y,&w,&h);moros_ui_bounds(&old->moros,d->w,d->h,&ox,&oy,&ow,&oh);if(old->moros_open&&d->moros_open&&(x!=ox||y!=oy||w!=ow||h!=oh))region(d,ox,oy,ow,oh);region(d,d->moros_open?x:ox,d->moros_open?y:oy,d->moros_open?w:ow,d->moros_open?h:oh);}}if(old->notes_open!=d->notes_open||(d->notes_open&&(old->note.length!=d->note.length||old->notes_status!=d->notes_status)))region(d,(d->w-NOTES_W)/2,(d->h-NOTES_H)/2,NOTES_W,NOTES_H);if(old->settings_open!=d->settings_open||(d->settings_open&&(old->settings_page!=d->settings_page||old->update_check_result!=d->update_check_result||old->update_request_result!=d->update_request_result||old->offline.status!=d->offline.status||old->offline.version.major!=d->offline.version.major||old->offline.version.minor!=d->offline.version.minor||old->offline.version.patch!=d->offline.version.patch||old->step!=d->step)))region(d,(d->w-SETTINGS_W)/2,(d->h-SETTINGS_H)/2,SETTINGS_W,SETTINGS_H);for(int i=0;i<ICON_COUNT;i++){int moved=old->icons[i].x!=d->icons[i].x||old->icons[i].y!=d->icons[i].y;int sel=(i==old->selected)!=(i==d->selected);if(moved||sel){region(d,old->icons[i].x,old->icons[i].y,desktop_icon_w(old),desktop_icon_h(old));if(moved)region(d,d->icons[i].x,d->icons[i].y,desktop_icon_w(d),desktop_icon_h(d));}}if(old->selected!=d->selected||old->step!=d->step||old->icons[old->selected].x!=d->icons[d->selected].x||old->icons[old->selected].y!=d->icons[d->selected].y)region(d,0,d->h-BOTTOM_H,d->w,BOTTOM_H);if(old->mouse_visible!=d->mouse_visible||old->mx!=d->mx||old->my!=d->my){if(old->mouse_visible)region(d,old->mx,old->my,8,15);if(d->mouse_visible)region(d,d->mx,d->my,8,15);}}
