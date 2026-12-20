#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include "signed_update.h"

struct host_io {
 const char*root;
 const char*tear_path;
 size_t tear_bytes;
 int free_override;
 uint64_t free_value;
};

static int safe_path(const struct host_io*h,const char*path,char*out,size_t cap){
 if(!path||!*path||path[0]=='/')return 0;
 size_t rn=strlen(h->root),pn=strlen(path);
 if(rn+1+pn+1>cap)return 0;
 for(size_t i=0;i<pn;i++){
  if(path[i]=='\\')return 0;
  if(path[i]=='.'&&(i==0||path[i-1]=='/')&&(path[i+1]==0||path[i+1]=='/'))return 0;
  if(path[i]=='.'&&i>=2&&path[i-1]=='.'&&path[i-2]=='/'&&(path[i+1]==0||path[i+1]=='/'))return 0;
 }
 memcpy(out,h->root,rn);out[rn]='/';memcpy(out+rn+1,path,pn+1);
 return 1;
}

static int mkdir_parents(const char*path){
 char copy[1024];size_t n=strlen(path);
 if(n>=sizeof copy)return 0;
 memcpy(copy,path,n+1);
 for(char*p=copy+1;*p;p++)if(*p=='/'){
  *p=0;
  if(mkdir(copy,0755)&&errno!=EEXIST)return 0;
  *p='/';
 }
 return 1;
}

static int read_file(void*context,const char*path,unsigned char*buf,size_t cap,size_t*got){
 struct host_io*h=context;char full[1024];
 if(!h||!buf||!got||!safe_path(h,path,full,sizeof full))return -1;
 FILE*f=fopen(full,"rb");
 if(!f)return errno==ENOENT?0:-1;
 struct stat st;
 if(fstat(fileno(f),&st)||!S_ISREG(st.st_mode)){fclose(f);return -1;}
 if((uint64_t)st.st_size>cap){fclose(f);return -2;}
 size_t size=(size_t)st.st_size;
 if(size&&fread(buf,1,size,f)!=size){fclose(f);return -1;}
 if(fclose(f))return -1;
 *got=size;return 1;
}

static int write_file(void*context,const char*path,const unsigned char*buf,size_t len){
 struct host_io*h=context;char full[1024];
 if(!h||(!buf&&len)||!safe_path(h,path,full,sizeof full)||!mkdir_parents(full))return 0;
 FILE*f=fopen(full,"wb");
 if(!f)return 0;
 size_t write_count=len;
 if(h->tear_path&&!strcmp(h->tear_path,path))write_count=h->tear_bytes<len?h->tear_bytes:len;
 if(write_count&&fwrite(buf,1,write_count,f)!=write_count){fclose(f);return 0;}
 int ok=!fflush(f)&&!fsync(fileno(f));
 if(fclose(f))ok=0;
 if(h->tear_path&&!strcmp(h->tear_path,path))return 0;
 return ok;
}

static int free_bytes(void*context,uint64_t*out){
 struct host_io*h=context;if(!h||!out)return 0;
 if(h->free_override){*out=h->free_value;return 1;}
 struct statvfs s;
 if(statvfs(h->root,&s))return 0;
 *out=(uint64_t)s.f_bavail*(uint64_t)s.f_frsize;return 1;
}

static const char*status_name(enum signed_update_status status){
 switch(status){
 case SU_OK:return "SU_OK";
 case SU_IO_ERROR:return "SU_IO_ERROR";
 case SU_BAD_KEY:return "SU_BAD_KEY";
 case SU_ABSENT:return "SU_ABSENT";
 case SU_UNSIGNED:return "SU_UNSIGNED";
 case SU_BAD_SIGNATURE:return "SU_BAD_SIGNATURE";
 case SU_INVALID_MANIFEST:return "SU_INVALID_MANIFEST";
 case SU_BAD_SIZE:return "SU_BAD_SIZE";
 case SU_BAD_HASH:return "SU_BAD_HASH";
 case SU_NOT_PE:return "SU_NOT_PE";
 case SU_NOT_NEWER:return "SU_NOT_NEWER";
 case SU_NO_SPACE:return "SU_NO_SPACE";
 case SU_BAD_RECOVERY:return "SU_BAD_RECOVERY";
 case SU_UNKNOWN_ACTIVE:return "SU_UNKNOWN_ACTIVE";
 case SU_NOT_STAGED:return "SU_NOT_STAGED";
 case SU_DENIED:return "SU_DENIED";
 case SU_STAGED:return "SU_STAGED";
 case SU_APPLIED:return "SU_APPLIED";
 case SU_ROLLED_BACK:return "SU_ROLLED_BACK";
 default:return "SU_UNKNOWN";
 }
}

int main(int argc,char**argv){
 struct host_io h={0};
 const char*command=0,*sha=0;
 for(int i=1;i<argc;i++){
  if(!strcmp(argv[i],"--root")&&i+1<argc)h.root=argv[++i];
  else if(!strcmp(argv[i],"--tear")&&i+1<argc){
   const char*value=argv[++i];const char*colon=strchr(value,':');
   if(!colon){fprintf(stderr,"bad --tear\n");return 2;}
   static char path[512];size_t n=(size_t)(colon-value);
   if(n>=sizeof path){fprintf(stderr,"bad --tear path\n");return 2;}
   memcpy(path,value,n);path[n]=0;h.tear_path=path;
   h.tear_bytes=(size_t)strtoull(colon+1,0,10);
  }else if(!strcmp(argv[i],"--free-bytes")&&i+1<argc){
   h.free_override=1;h.free_value=strtoull(argv[++i],0,10);
  }else if(!command)command=argv[i];
  else if(!sha)sha=argv[i];
  else{fprintf(stderr,"unexpected argument\n");return 2;}
 }
 if(!h.root||!command){fprintf(stderr,"usage: signed_update_host --root DIR [--tear PATH:N] [--free-bytes N] inspect|stage|apply SHA|rollback\n");return 2;}
 if(!strcmp(command,"apply")&&!sha){fprintf(stderr,"apply needs SHA\n");return 2;}
 if(strcmp(command,"inspect")&&strcmp(command,"stage")&&strcmp(command,"apply")&&strcmp(command,"rollback")){
  fprintf(stderr,"unknown command\n");return 2;
 }
 unsigned char*workspace=malloc(SIGNED_UPDATE_WORKSPACE_SIZE);
 if(!workspace){fprintf(stderr,"allocation failed\n");return 3;}
 struct signed_update_io io={&h,read_file,write_file,write_file,free_bytes,0,0,0,0,0};
 struct signed_update_report report;
 enum signed_update_status status;
 if(!strcmp(command,"inspect")){signed_update_inspect(&io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);status=report.status;}
 else if(!strcmp(command,"stage"))status=signed_update_stage(&io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
 else if(!strcmp(command,"apply"))status=signed_update_apply(&io,sha,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
 else status=signed_update_rollback(&io,workspace,SIGNED_UPDATE_WORKSPACE_SIZE,&report);
 printf("STATUS=%s VERSION=%u ACTIVE=%u FACTORY=%u SHA=%s\n",status_name(status),
        report.version,report.active_version,report.factory_version,report.sha);
 printf("%s\n",signed_update_status_text(status));
 free(workspace);
 return 0;
}
