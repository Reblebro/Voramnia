#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "state.h"
#include "input.h"
#include "graphics.h"
static unsigned char disk[5][512],backup[5][512];static int tear=-1;
static int rd(void*c,uint64_t s,void*p){(void)c;if(s>=5)return 0;memcpy(p,disk[s],512);return 1;}
static int wr(void*c,uint64_t s,const void*p){(void)c;if(s<3||s>4)return 0;memcpy(disk[s],p,tear<0?512:(unsigned)tear);return tear<0||tear==512;}
static int flush(void*c){(void)c;return 1;}
int main(void){
 struct state_io io={0,rd,wr,flush};struct desktop d,old;struct note n;uint64_t g;
 desktop_init(&d,640,480);state_format_header(disk[0]);assert(state_note_load(&io,&n,&g)==0&&g==0);
 d.notes_storage=1;desktop_action(&d,NOTES);assert(d.notes_open);
 struct keyboard k={0};enum action a=SAVE;unsigned char c;
 assert(keyboard_editor_byte(&k,0x1e,&a,&c)&&c=='A'&&desktop_note_char(&d,c));
 assert(!keyboard_editor_byte(&k,0x9e,&a,&c));assert(keyboard_editor_byte(&k,0x39,&a,&c)&&c==' '&&desktop_note_char(&d,c));
 assert(keyboard_editor_byte(&k,0x1c,&a,&c)&&c=='\n'&&desktop_note_char(&d,c));
 assert(keyboard_editor_byte(&k,0x0e,&a,&c)&&c==8&&desktop_note_char(&d,c));
 assert(d.note.length==2&&d.notes_status==NOTE_DIRTY);assert(state_note_save(&io,&d.note,&g)==1&&g==1);
 memcpy(backup,disk,sizeof disk);
 assert(desktop_note_char(&d,'B'));
 for(tear=0;tear<=512;tear++){memcpy(disk,backup,sizeof disk);int r=state_note_save(&io,&d.note,&g);assert(r==(tear==512?1:-1));assert(state_note_load(&io,&n,&g)==1);assert((g==1&&n.length==2)||(g==2&&n.length==3));assert(!memcmp(n.text,d.note.text,n.length));assert(!memcmp(disk,backup,3*512));}
 tear=-1;memcpy(disk,backup,sizeof disk);assert(state_note_save(&io,&d.note,&g)==1&&g==2);
 for(unsigned i=0;i<512;i++){disk[4][i]^=1;assert(state_note_load(&io,&n,&g)==1&&g==1);disk[4][i]^=1;}
 assert(state_note_load(&io,&n,&g)==1&&g==2&&n.length==3);
 desktop_action(&d,CLOSE_SETTINGS);desktop_action(&d,RESET);assert(d.note.length==3&&!d.notes_open);
 size_t bytes=640u*480u*4;uint32_t*p=malloc(bytes),*q=malloc(bytes);assert(p&&q);
 struct boot_info b={.framebuffer=(uintptr_t)p,.framebuffer_size=bytes,.width=640,.height=480,.stride=640,.format=1},f=b;f.framebuffer=(uintptr_t)q;
 draw_desktop(&b,&d);old=d;desktop_action(&d,NOTES);redraw_desktop(&b,&old,&d);draw_desktop(&f,&d);assert(!memcmp(p,q,bytes));
 old=d;assert(desktop_note_char(&d,'Z'));redraw_desktop(&b,&old,&d);draw_desktop(&f,&d);assert(!memcmp(p,q,bytes));
 while(d.note.length<NOTE_CAPACITY)assert(desktop_note_char(&d,'\n'));
 assert(!desktop_note_char(&d,'X'));assert(!desktop_note_char(&d,1));
 draw_desktop(&b,&d);old=d;desktop_action(&d,CLOSE_SETTINGS);redraw_desktop(&b,&old,&d);draw_desktop(&f,&d);assert(!memcmp(p,q,bytes));
 free(p);free(q);puts("PASS: Notes keyboard input, bounded editor, framebuffer equivalence, 513 torn writes, 512 corruptions, independent layout sectors.");
}
