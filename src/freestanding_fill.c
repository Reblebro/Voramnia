#include <stddef.h>
/* Clang may lower large zero initializers to memset even in EFI. Keep
 * this implementation leaf-only; the volatile stores prevent recursion. */
void *memset(void*dst,int byte,size_t n){
 volatile unsigned char*p=dst;
 for(size_t i=0;i<n;i++)p[i]=(unsigned char)byte;
 return dst;
}

void *memcpy(void*dst,const void*src,size_t n){
 volatile unsigned char*p=dst;
 const unsigned char*q=src;
 for(size_t i=0;i<n;i++)p[i]=q[i];
 return dst;
}
