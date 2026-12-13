#include "input.h"
int keyboard_byte(struct keyboard*k,unsigned char sc,enum action*a){if(k->skip){k->skip--;return 0;}if(sc==0xe1){k->extended=0;k->skip=5;return 0;}if(sc==0xe0){k->extended=1;return 0;}unsigned ext=k->extended;k->extended=0;if(sc&0x80)return 0;if(ext){switch(sc){case 0x4b:*a=LEFT;break;case 0x4d:*a=RIGHT;break;case 0x48:*a=UP;break;case 0x50:*a=DOWN;break;case 0x47:*a=RESET;break;case 0x53:*a=FILE_DELETE;break;default:return 0;}}else{switch(sc){case 0x0f:*a=NEXT;break;case 0x3c:*a=SAVE;break;case 0x3d:*a=SETTINGS;break;case 0x3e:*a=CHECK_UPDATES;break;case 0x3f:*a=NOTES;break;case 0x40:*a=REQUEST_UPDATE;break;case 0x41:*a=CANCEL_UPDATE;break;case 0x42:*a=MOROS;break;case 0x43:*a=MOROS_FAVORITE;break;case 0x44:*a=MOROS_IMPORT;break;case 0x57:*a=MOROS_DETAILS;break;case 0x58:*a=FILES;break;case 0x01:*a=CLOSE_SETTINGS;break;case 0x39:*a=STEP;break;case 0x1c:*a=APPEARANCE_APPLY;break;default:return 0;}}return 1;}
int keyboard_editor_byte(struct keyboard*k,unsigned char sc,enum action*a,unsigned char*c){
 *c=0;
 if(!k->extended&&!k->skip&&!(sc&0x80)){
  static const char keys[58]={[2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',[12]='-',[14]=8,[16]='Q',[17]='W',[18]='E',[19]='R',[20]='T',[21]='Y',[22]='U',[23]='I',[24]='O',[25]='P',[28]='\n',[30]='A',[31]='S',[32]='D',[33]='F',[34]='G',[35]='H',[36]='J',[37]='K',[38]='L',[39]=':',[44]='Z',[45]='X',[46]='C',[47]='V',[48]='B',[49]='N',[50]='M',[51]=',',[52]='.',[53]='/',[57]=' '};
  if(sc<sizeof keys&&keys[sc]){*c=(unsigned char)keys[sc];return 1;}
 }
 return keyboard_byte(k,sc,a);
}
int mouse_byte(struct mouse*m,unsigned char b,int*dx,int*dy,unsigned*buttons){if(!m->count&&!(b&8))return 0;m->packet[m->count++]=b;if(m->count!=3)return 0;m->count=0;unsigned flags=m->packet[0];*buttons=flags&7;*dx=flags&0x40?0:(int)m->packet[1]-(flags&0x10?256:0);*dy=flags&0x80?0:-((int)m->packet[2]-(flags&0x20?256:0));return 1;}
