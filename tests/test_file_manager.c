#include "file_manager.h"
#include <assert.h>
int main(void){
 static vf_store s;vf_init(&s);s.mounted=1;file_manager f;fm_init(&f);fm_bind(&f,&s);fm_toggle(&f);
 fm_key(&f,FM_FOLDER);fm_char(&f,'D');fm_char(&f,'\n');assert(vf_find(&s,0,"D"));
 fm_key(&f,FM_ENTER);assert(f.parent==1);fm_key(&f,FM_NEW);fm_char(&f,'A');fm_char(&f,'\n');
 fm_key(&f,FM_ENTER);assert(f.mode==FM_EDIT);fm_char(&f,'H');fm_char(&f,'I');fm_key(&f,FM_SAVE);assert(f.save_pending&&s.e[1].length==2);
 fm_char(&f,'!');fm_key(&f,FM_BACK);assert(f.mode==FM_DISCARD);fm_key(&f,FM_ENTER);assert(f.mode==FM_LIST&&s.e[1].length==2);
 fm_key(&f,FM_NAME);fm_char(&f,8);fm_char(&f,'B');fm_char(&f,'\n');assert(vf_find(&s,1,"B")==2);
 fm_key(&f,FM_REMOVE);assert(s.e[1].kind);fm_key(&f,FM_ENTER);assert(!s.e[1].kind);
}
