#define _GNU_SOURCE
#include "disk_update_io.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static int relative_path_ok(const char *rel){
 if(!rel||!*rel||rel[0]=='/')return 0;
 const char *p=rel;
 while(*p){
  const char *q=p;
  while(*q&&*q!='/')q++;
  size_t n=(size_t)(q-p);
  if(!n)return 0;
  if((n==1&&p[0]=='.')||(n==2&&p[0]=='.'&&p[1]=='.'))return 0;
  p=*q?q+1:q;
 }
 return 1;
}

static int join_rel(const char *root,const char *rel,char *out,size_t cap){
 if(!root||!*root||!relative_path_ok(rel)||!out||!cap)return 0;
 size_t rn=strlen(root),rnrel=strlen(rel);
 if(rn+1+rnrel>=cap)return 0;
 memcpy(out,root,rn);
 out[rn]='/';
 memcpy(out+rn+1,rel,rnrel+1);
 return 1;
}

static int fsync_fd(int fd){
 for(;;){
  if(fsync(fd)==0)return 1;
  if(errno!=EINTR)return 0;
 }
}

static int fsync_path(const char *path,int flags){
 int fd=open(path,flags);
 if(fd<0)return 0;
 int ok=fsync_fd(fd);
 if(close(fd)!=0)ok=0;
 return ok;
}

static int fsync_parent(const char *full){
 char dir[DISK_UPDATE_IO_PATH_CAP];
 size_t n=strlen(full);
 if(n>=sizeof dir||!n)return 0;
 memcpy(dir,full,n+1);
 char *slash=strrchr(dir,'/');
 if(!slash)return 0;
 if(slash==dir)slash[1]=0;
 else *slash=0;
 return fsync_path(dir,O_RDONLY|O_DIRECTORY);
}

static int mkdir_one(const char *path){
 if(mkdir(path,0755)==0)return fsync_parent(path);
 if(errno==EEXIST){
  struct stat st;
  if(stat(path,&st)==0&&S_ISDIR(st.st_mode))return 1;
 }
 return 0;
}

static int ensure_parent_dirs(const char *root,const char *full){
 char tmp[DISK_UPDATE_IO_PATH_CAP];
 size_t n=strlen(full);
 if(n>=sizeof tmp)return 0;
 memcpy(tmp,full,n+1);
 char *slash=strrchr(tmp,'/');
 if(!slash)return 0;
 *slash=0;
 size_t root_len=strlen(root);
 if(strncmp(tmp,root,root_len)!=0)return 0;
 for(char *p=tmp+root_len;*p;p++){
  if(*p!='/'||p==tmp+root_len)continue;
  char saved=*p;
  *p=0;
  if(!mkdir_one(tmp))return 0;
  *p=saved;
 }
 if(tmp[root_len]==0)return 1;
 return mkdir_one(tmp);
}

static int disk_read(void *ctx,const char *path,unsigned char *buf,size_t cap,size_t *got){
 struct disk_update_io *d=ctx;
 char full[DISK_UPDATE_IO_PATH_CAP];
 if(!d||!buf||!got||!join_rel(d->root,path,full,sizeof full))return -1;
 int fd=open(full,O_RDONLY);
 if(fd<0)return errno==ENOENT?0:-1;
 size_t total=0;
 int result=1;
 for(;;){
  if(total==cap){
   unsigned char extra=0;
   ssize_t r=read(fd,&extra,1);
   if(r<0){
    if(errno==EINTR)continue;
    result=-1;
   }else if(r>0){
    result=-2;
   }
   break;
  }
  ssize_t r=read(fd,buf+total,cap-total);
  if(r<0){
   if(errno==EINTR)continue;
   result=-1;
   break;
  }
  if(!r)break;
  total+=(size_t)r;
 }
 if(close(fd)!=0&&result==1)result=-1;
 if(result==1)*got=total;
 return result;
}

static int disk_write(void *ctx,const char *path,const unsigned char *buf,size_t len){
 struct disk_update_io *d=ctx;
 char full[DISK_UPDATE_IO_PATH_CAP];
 if(!d||(!buf&&len)||!join_rel(d->root,path,full,sizeof full))return 0;
 if(d->read_only)return 0;
 if(d->fail_write_path&&!strcmp(d->fail_write_path,path)){
  /* Simulate an existing destination being removed before the forced create
   * failure, matching the UEFI delete-then-create write path. */
  if(unlink(full)!=0&&errno!=ENOENT)return 0;
  return 0;
 }
 if(d->kill_before_write_path&&!strcmp(path,d->kill_before_write_path)){
  raise(SIGKILL);
  return 0;
 }
 if(!ensure_parent_dirs(d->root,full))return 0;
 int fd=open(full,O_WRONLY|O_CREAT|O_TRUNC,0644);
 if(fd<0)return 0;
 if(d->kill_partial_write_path&&!strcmp(path,d->kill_partial_write_path)){
  size_t n=d->kill_partial_write_bytes;
  if(n>len)n=len;
  size_t off=0;
  while(off<n){
   ssize_t w=write(fd,buf+off,n-off);
   if(w<0){
    if(errno==EINTR)continue;
    break;
   }
   if(!w)break;
   off+=(size_t)w;
  }
  raise(SIGKILL);
  return 0;
 }
 size_t off=0;
 int ok=1;
 while(off<len){
  ssize_t w=write(fd,buf+off,len-off);
  if(w<0){
   if(errno==EINTR)continue;
   ok=0;
   break;
  }
  if(!w){
   ok=0;
   break;
  }
  off+=(size_t)w;
 }
 if(d->kill_after_write_before_fsync_path&&
    !strcmp(path,d->kill_after_write_before_fsync_path)){
  raise(SIGKILL);
  return 0;
 }
 if(ok&&!fsync_fd(fd))ok=0;
 if(close(fd)!=0)ok=0;
 if(ok&&!fsync_parent(full))ok=0;
 return ok;
}

static int disk_free(void *ctx,uint64_t *out){
 struct disk_update_io *d=ctx;
 if(!d||!out)return 0;
 if(d->has_free_bytes){*out=d->set_free_bytes;return 1;}
 if(d->read_only){*out=0;return 1;}
 struct statvfs st;
 if(statvfs(d->root,&st)!=0)return 0;
 uint64_t blocks=(uint64_t)st.f_bavail;
 uint64_t size=(uint64_t)st.f_frsize;
 if(size&&blocks>UINT64_MAX/size)blocks=UINT64_MAX/size;
 *out=blocks*size;
 return 1;
}

static int disk_rename(void *ctx,const char *from,const char *to){
 struct disk_update_io *d=ctx;
 char src[DISK_UPDATE_IO_PATH_CAP],dst[DISK_UPDATE_IO_PATH_CAP];
 if(!d||!join_rel(d->root,from,src,sizeof src)||!join_rel(d->root,to,dst,sizeof dst))return 0;
 if(d->read_only)return 0;
 if(d->fail_rename_to&&!strcmp(d->fail_rename_to,to)&&
    (!d->fail_rename_from||!strcmp(d->fail_rename_from,from)))return 0;
 if(d->kill_before_rename_to&&!strcmp(to,d->kill_before_rename_to)&&
    (!d->kill_before_rename_from||!strcmp(from,d->kill_before_rename_from))){
  raise(SIGKILL);
  return 0;
 }
 if(!ensure_parent_dirs(d->root,dst))return 0;
 if(rename(src,dst)!=0)return 0;
 if(!fsync_parent(src))return 0;
 if(strcmp(src,dst)!=0&&!fsync_parent(dst))return 0;
 if(d->kill_after_rename_to&&!strcmp(to,d->kill_after_rename_to)&&
    (!d->kill_after_rename_from||!strcmp(from,d->kill_after_rename_from))){
  raise(SIGKILL);
  return 0;
 }
 return 1;
}

static int disk_delete(void *ctx,const char *path){
 struct disk_update_io *d=ctx;
 char full[DISK_UPDATE_IO_PATH_CAP];
 if(!d||!join_rel(d->root,path,full,sizeof full))return 0;
 if(d->read_only)return 0;
 if(d->fail_delete_path&&!strcmp(d->fail_delete_path,path))return 0;
 if(unlink(full)!=0)return errno==ENOENT?1:0;
 return fsync_parent(full);
}

static int disk_list(void *ctx,const char *path,void (*visit)(void*,const char*),void *visit_ctx){
 struct disk_update_io *d=ctx;
 char full[DISK_UPDATE_IO_PATH_CAP];
 if(!d||!visit||!join_rel(d->root,path,full,sizeof full))return 0;
 DIR *dir=opendir(full);
 if(!dir)return errno==ENOENT?1:0;
 int ok=1;
 for(;;){
  errno=0;
  struct dirent *entry=readdir(dir);
  if(!entry){
   if(errno)ok=0;
   break;
  }
  if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;
  visit(visit_ctx,entry->d_name);
 }
 if(closedir(dir)!=0)ok=0;
 return ok;
}

static int host_path_writable(const struct disk_update_io *d,const char *rel){
 char full[DISK_UPDATE_IO_PATH_CAP];
 if(!d||!join_rel(d->root,rel,full,sizeof full))return 1;
 struct stat st;
 if(stat(full,&st)==0){
  if(!(st.st_mode&(S_IWUSR|S_IWGRP|S_IWOTH)))return 0;
  return access(full,W_OK)==0;
 }
 if(errno!=ENOENT)return 0;
 char *slash=strrchr(full,'/');
 if(!slash)return 1;
 *slash=0;
 if(stat(full,&st)==0){
  if(!S_ISDIR(st.st_mode))return 0;
  if(!(st.st_mode&(S_IWUSR|S_IWGRP|S_IWOTH)))return 0;
  return access(full,W_OK|X_OK)==0;
 }
 return d->root[0]&&access(d->root,W_OK|X_OK)==0;
}
static int disk_store_state(void *ctx,const char *path){
 struct disk_update_io *d=ctx;
 (void)path;
 if(!d)return 0;
 if(d->read_only)return 2;
 if(!d->root[0])return 0;
 struct statvfs st;
 if(statvfs(d->root,&st)==0){
#ifdef ST_RDONLY
  if(st.f_flag&ST_RDONLY)return 2;
#endif
 }
 if(access(d->root,W_OK|X_OK)!=0)return 2;
 char staging[DISK_UPDATE_IO_PATH_CAP];
 if(join_rel(d->root,"VORAMNIA/STAGING",staging,sizeof staging)){
  struct stat dir;
  if(stat(staging,&dir)==0){
   if(!S_ISDIR(dir.st_mode))return 2;
   if(!(dir.st_mode&(S_IWUSR|S_IWGRP|S_IWOTH)))return 2;
   if(access(staging,W_OK|X_OK)!=0)return 2;
  }else if(errno!=ENOENT)return 2;
 }
 return 0;
}
static int disk_failure_reason(void *ctx,const char *path){
 struct disk_update_io *d=ctx;
 if(!d||!path)return 0;
 if(d->read_only)return 2;
 if(d->fail_write_path&&!strcmp(d->fail_write_path,path))
  return d->fail_write_reason?d->fail_write_reason:3;
 if(d->fail_rename_to&&!strcmp(d->fail_rename_to,path))
  return d->fail_rename_reason?d->fail_rename_reason:3;
 if(d->fail_delete_path&&!strcmp(d->fail_delete_path,path))
  return d->fail_delete_reason?d->fail_delete_reason:3;
 if(!host_path_writable(d,path))return 3;
 return 0;
}

int disk_update_io_init(struct disk_update_io *d,const char *root){
 if(!d||!root||!*root)return 0;
 memset(d,0,sizeof *d);
 size_t n=strlen(root);
 while(n>1&&root[n-1]=='/')n--;
 if(!n||n>=sizeof d->root)return 0;
 memcpy(d->root,root,n);
 d->root[n]=0;
 d->io.ctx=d;
 d->io.read_file=disk_read;
 d->io.write_file=disk_write;
 d->io.replace_file=disk_write;
 d->io.free_bytes=disk_free;
 d->io.rename_file=disk_rename;
 d->io.delete_file=disk_delete;
 d->io.list_dir=disk_list;
 d->io.store_state=disk_store_state;
 d->io.io_failure_reason=disk_failure_reason;
 return 1;
}
