#define _GNU_SOURCE
#include "mtools_update_io.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int child_path_cap(size_t cap,const char *fmt,const char *a,const char *b,const char *c,
 char *out,size_t out_cap){
 int n;
 if(c) n=snprintf(out,out_cap,fmt,a,b,c);
 else if(b) n=snprintf(out,out_cap,fmt,a,b);
 else n=snprintf(out,out_cap,fmt,a);
 (void)cap;
 return n>0&&(size_t)n<out_cap;
}

static int run_capture(char *const argv[],char **out,size_t *out_len,char *err,size_t err_cap,
 int *exit_code){
 *out=0;*out_len=0;
 if(err&&err_cap)err[0]=0;
 if(exit_code)*exit_code=-1;
 int out_pipe[2],err_pipe[2];
 if(pipe(out_pipe)!=0)return 0;
 if(pipe(err_pipe)!=0){
  close(out_pipe[0]);close(out_pipe[1]);
  return 0;
 }
 pid_t pid=fork();
 if(pid<0){
  close(out_pipe[0]);close(out_pipe[1]);close(err_pipe[0]);close(err_pipe[1]);
  return 0;
 }
 if(pid==0){
  close(out_pipe[0]);close(err_pipe[0]);
  if(dup2(out_pipe[1],STDOUT_FILENO)<0||dup2(err_pipe[1],STDERR_FILENO)<0)_exit(126);
  close(out_pipe[1]);close(err_pipe[1]);
  execvp(argv[0],argv);
  _exit(127);
 }
 close(out_pipe[1]);close(err_pipe[1]);
 size_t cap=1024u,len=0,elen=0;
 char *buf=malloc(cap);
 if(!buf){
  close(out_pipe[0]);close(err_pipe[0]);
  int st=0;while(waitpid(pid,&st,0)<0&&errno==EINTR){}
  return 0;
 }
 buf[0]=0;
 struct pollfd fds[2];
 fds[0].fd=out_pipe[0];fds[0].events=POLLIN;fds[0].revents=0;
 fds[1].fd=err_pipe[0];fds[1].events=POLLIN;fds[1].revents=0;
 int open_fds=2,alloc_failed=0;
 while(open_fds>0){
  int pr=poll(fds,2,-1);
  if(pr<0){
   if(errno==EINTR)continue;
   break;
  }
  for(int i=0;i<2;i++){
   if(fds[i].fd<0)continue;
   if(!(fds[i].revents&(POLLIN|POLLHUP|POLLERR)))continue;
   char chunk[1024];
   ssize_t got=read(fds[i].fd,chunk,sizeof chunk);
   if(got>0){
    if(i==0){
     size_t need=len+(size_t)got+1u;
     while(need>cap){
      size_t next=cap*2u;
      if(next<need)next=need;
      char *grown=realloc(buf,next);
      if(!grown){alloc_failed=1;break;}
      buf=grown;cap=next;
     }
     if(!alloc_failed){
      memcpy(buf+len,chunk,(size_t)got);
      len+=(size_t)got;
      buf[len]=0;
     }
    }else if(err&&err_cap){
     size_t room=err_cap-1u-elen;
     size_t take=(size_t)got<room?(size_t)got:room;
     memcpy(err+elen,chunk,take);
     elen+=take;
     err[elen]=0;
    }
   }else if(got==0||(got<0&&errno!=EINTR)){
    close(fds[i].fd);
    fds[i].fd=-1;
    open_fds--;
   }
  }
  if(alloc_failed)break;
 }
 for(int i=0;i<2;i++)if(fds[i].fd>=0)close(fds[i].fd);
 int status=0;
 while(waitpid(pid,&status,0)<0&&errno==EINTR){}
 int code=WIFEXITED(status)?WEXITSTATUS(status):(WIFSIGNALED(status)?128+WTERMSIG(status):1);
 if(exit_code)*exit_code=code;
 if(alloc_failed){
  free(buf);
  return 0;
 }
 if(!buf){
  buf=malloc(1);
  if(!buf)return 0;
  len=0;buf[0]=0;
 }
 *out=buf;*out_len=len;
 return 1;
}

static int err_has(const char *err,const char *needle){
 return err&&needle&&strstr(err,needle)!=0;
}

static int run_ignore(char *const argv[],char *err,size_t err_cap,int *code){
 char *out=0;size_t out_len=0;
 int ok=run_capture(argv,&out,&out_len,err,err_cap,code);
 free(out);
 return ok;
}

static int read_host_file(const char *path,unsigned char *buf,size_t cap,size_t *got){
 if(got)*got=0;
 int fd=open(path,O_RDONLY);
 if(fd<0)return -1;
 struct stat st;
 if(fstat(fd,&st)!=0||st.st_size<0){
  close(fd);return -1;
 }
 if((uint64_t)st.st_size>(uint64_t)cap){
  close(fd);return -2;
 }
 size_t len=(size_t)st.st_size,off=0;
 while(off<len){
  ssize_t r=read(fd,buf+off,len-off);
  if(r<0){
   if(errno==EINTR)continue;
   close(fd);return -1;
  }
  if(!r){
   close(fd);return -1;
  }
  off+=(size_t)r;
 }
 if(close(fd)!=0)return -1;
 if(got)*got=len;
 return 1;
}

static int mtools_read(void *ctx,const char *rel,unsigned char *buf,size_t cap,size_t *got){
 struct mtools_update_io *m=ctx;
 if(got)*got=0;
 if(!m||!rel||!*rel||(!buf&&cap))return -1;
 char tmp[MTOOLS_UPDATE_PATH_CAP],src[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof tmp,"%s/read-XXXXXX",m->tempdir,0,0,tmp,sizeof tmp))return -1;
 int fd=mkstemp(tmp);
 if(fd<0)return -1;
 close(fd);
 unlink(tmp);
 if(!child_path_cap(sizeof src,"::/%s",rel,0,0,src,sizeof src)){
  unlink(tmp);return -1;
 }
 char *argv[]={"mcopy","-o","-i",m->image,src,tmp,0};
 char err[512];int code=0;
 if(!run_ignore(argv,err,sizeof err,&code)){
  unlink(tmp);return -1;
 }
 if(code!=0){
  unlink(tmp);
  return err_has(err,"not found")?0:-1;
 }
 int r=read_host_file(tmp,buf,cap,got);
 unlink(tmp);
 return r;
}

static int ensure_parent_dirs(struct mtools_update_io *m,const char *rel){
 char full[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof full,"::/%s",rel,0,0,full,sizeof full))return 0;
 for(char *p=full+3;*p;p++){
  if(*p!='/')continue;
  *p=0;
  char *argv[]={"mmd","-i",m->image,full,0};
  char err[256];int code=0;
  (void)run_ignore(argv,err,sizeof err,&code);
  *p='/';
 }
 return 1;
}

static int mtools_write(void *ctx,const char *rel,const unsigned char *buf,size_t len){
 struct mtools_update_io *m=ctx;
 if(!m||!rel||!*rel||(!buf&&len))return 0;
 char tmp[MTOOLS_UPDATE_PATH_CAP],dst[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof tmp,"%s/write-XXXXXX",m->tempdir,0,0,tmp,sizeof tmp))return 0;
 int fd=mkstemp(tmp);
 if(fd<0)return 0;
 size_t off=0;
 while(off<len){
  ssize_t w=write(fd,buf+off,len-off);
  if(w<0){
   if(errno==EINTR)continue;
   close(fd);unlink(tmp);return 0;
  }
  if(!w){close(fd);unlink(tmp);return 0;}
  off+=(size_t)w;
 }
 if(close(fd)!=0){unlink(tmp);return 0;}
 if(!ensure_parent_dirs(m,rel)||
    !child_path_cap(sizeof dst,"::/%s",rel,0,0,dst,sizeof dst)){
  unlink(tmp);return 0;
 }
 char *argv[]={"mcopy","-o","-i",m->image,tmp,dst,0};
 char err[512];int code=0;
 int ok=run_ignore(argv,err,sizeof err,&code);
 unlink(tmp);
 return ok&&code==0;
}

static int mtools_free(void *ctx,uint64_t *out){
 struct mtools_update_io *m=ctx;
 if(!m||!out)return 0;
 char *argv[]={"mdir","-i",m->image,"::/",0};
 char *text=0;size_t text_len=0;char err[256];int code=0;
 if(!run_capture(argv,&text,&text_len,err,sizeof err,&code))return 0;
 int ok=0;
 if(code==0&&text){
  const char *mark=strstr(text,"bytes free");
  if(mark){
   const char *line=mark;
   while(line>text&&line[-1]!='\n')line--;
   uint64_t value=0;int digits=0,bad=0;
   for(const char *p=line;p<mark;p++){
    if(*p>='0'&&*p<='9'){
     digits=1;
     uint64_t d=(uint64_t)(*p-'0');
     if(value>(UINT64_MAX-d)/10u){bad=1;break;}
     value=value*10u+d;
    }else if(*p!=' '&&*p!='\t'&&*p!='\r'){
     bad=1;break;
    }
   }
   if(!bad&&digits){*out=value;ok=1;}
  }
 }
 free(text);
 return ok;
}

static int mtools_rename(void *ctx,const char *from,const char *to){
 struct mtools_update_io *m=ctx;
 if(!m||!from||!*from||!to||!*to)return 0;
 if(!strcmp(from,to))return 1;
 char src[MTOOLS_UPDATE_PATH_CAP],dst[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof src,"::/%s",from,0,0,src,sizeof src)||
    !child_path_cap(sizeof dst,"::/%s",to,0,0,dst,sizeof dst))return 0;
 if(!ensure_parent_dirs(m,to))return 0;
 char *argv[]={"mmove","-o","-i",m->image,src,dst,0};
 char err[512];int code=0;
 int ok=run_ignore(argv,err,sizeof err,&code);
 return ok&&code==0;
}

static int mtools_delete(void *ctx,const char *rel){
 struct mtools_update_io *m=ctx;
 if(!m||!rel||!*rel)return 0;
 char path[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof path,"::/%s",rel,0,0,path,sizeof path))return 0;
 char *argv[]={"mdel","-i",m->image,path,0};
 char err[512];int code=0;
 if(!run_ignore(argv,err,sizeof err,&code))return 0;
 if(code==0)return 1;
 return err_has(err,"not found")?1:0;
}

static int mtools_list(void *ctx,const char *rel,void (*visit)(void*,const char*),void *visit_ctx){
 struct mtools_update_io *m=ctx;
 if(!m||!rel||!visit)return 0;
 char dir[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof dir,"::/%s",rel,0,0,dir,sizeof dir))return 0;
 char *argv[]={"mdir","-b","-i",m->image,dir,0};
 char *text=0;size_t text_len=0;char err[512];int code=0;
 if(!run_capture(argv,&text,&text_len,err,sizeof err,&code))return 0;
 if(code!=0){
  int missing=err_has(err,"not found");
  free(text);
  return missing?1:0;
 }
 char prefix[MTOOLS_UPDATE_PATH_CAP];
 if(!child_path_cap(sizeof prefix,"::/%s/",rel,0,0,prefix,sizeof prefix)){
  free(text);return 0;
 }
 size_t prefix_len=strlen(prefix);
 char *line=text;
 while(line&&*line){
  char *next=strchr(line,'\n');
  if(next)*next=0;
  size_t len=strlen(line);
  while(len&&line[len-1]=='\r')line[--len]=0;
  if(len>prefix_len&&!strncmp(line,prefix,prefix_len)){
   char *name=line+prefix_len;
   if(len&&name[strlen(name)-1]=='/')name[strlen(name)-1]=0;
   if(*name&&!strchr(name,'/'))visit(visit_ctx,name);
  }
  if(!next)break;
  line=next+1;
 }
 free(text);
 return 1;
}

static int image_writable(struct mtools_update_io *m){
 if(!m)return 0;
 int fd=open(m->image,O_RDWR);
 if(fd<0)return 0;
 close(fd);
 return 1;
}

static int mtools_store_state(void *ctx,const char *path){
 struct mtools_update_io *m=ctx;
 (void)path;
 if(!m)return 0;
 if(!image_writable(m))return 2;
 return 0;
}

static int mtools_failure_reason(void *ctx,const char *path){
 struct mtools_update_io *m=ctx;
 if(!m||!path||!*path)return 0;
 if(!image_writable(m))return 2;
 uint64_t free_bytes=0;
 if(mtools_free(m,&free_bytes)&&free_bytes==0)return 1;
 return 0;
}

int mtools_update_io_init(struct mtools_update_io *m,const char *image,const char *tempdir){
 if(!m||!image||!*image||!tempdir||!*tempdir)return 0;
 memset(m,0,sizeof *m);
 char resolved[MTOOLS_UPDATE_PATH_CAP];
 if(!realpath(image,resolved)||strlen(resolved)>=sizeof m->image)return 0;
 strcpy(m->image,resolved);
 if(!realpath(tempdir,resolved)||strlen(resolved)>=sizeof m->tempdir)return 0;
 strcpy(m->tempdir,resolved);
 m->io.ctx=m;
 m->io.read_file=mtools_read;
 m->io.write_file=mtools_write;
 m->io.replace_file=mtools_write;
 m->io.free_bytes=mtools_free;
 m->io.rename_file=mtools_rename;
 m->io.delete_file=mtools_delete;
 m->io.list_dir=mtools_list;
 m->io.store_state=mtools_store_state;
 m->io.io_failure_reason=mtools_failure_reason;
 return 1;
}
