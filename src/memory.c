#include "memory.h"
static uint64_t read64(const unsigned char*p){uint64_t x=0;for(unsigned i=0;i<8;i++)x|=(uint64_t)p[i]<<(8*i);return x;}
static uint32_t read32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int insert(struct physmem*m,uint64_t lo,uint64_t hi){if(lo>=hi)return 1;if(m->count==MAX_RANGES)return 0;size_t i=m->count;while(i&&m->free[i-1].base>lo){m->free[i]=m->free[i-1];i--;}m->free[i]=(struct mem_range){lo,(hi-lo)/PAGE_SIZE};m->count++;return 1;}
int phys_init(struct physmem*m,const void*map,size_t len,size_t stride,uint64_t fb,uint64_t fbsize){m->count=m->owned_count=0;m->total_pages=m->free_pages=0;if(!map||stride<40||len%stride||!len||len/stride>8192||fbsize>UINT64_MAX-fb)return 0;const unsigned char*p=map;uint64_t flo=fb&~(PAGE_SIZE-1),fend=fb+fbsize;if(fend>UINT64_MAX-(PAGE_SIZE-1))return 0;uint64_t fhi=(fend+PAGE_SIZE-1)&~(PAGE_SIZE-1);
 for(size_t i=0;i<len;i+=stride){uint64_t lo=read64(p+i+8),n=read64(p+i+24);if(!n)continue;if((lo&(PAGE_SIZE-1))||n>(UINT64_MAX-lo)/PAGE_SIZE)goto fail;uint64_t hi=lo+n*PAGE_SIZE;
  /* Reject ambiguous overlapping maps, including reserved descriptors. */
  for(size_t j=0;j<i;j+=stride){uint64_t b=read64(p+j+8),k=read64(p+j+24);if(k&&lo<b+k*PAGE_SIZE&&b<hi)goto fail;}
  if(read32(p+i)!=7||(read64(p+i+32)&(1ULL<<63)))continue;
  if(lo<PAGE_SIZE)lo=PAGE_SIZE;
  if(fbsize&&lo<fhi&&flo<hi){if(!insert(m,lo,flo<hi?flo:hi)||!insert(m,fhi>lo?fhi:lo,hi))goto fail;}else if(!insert(m,lo,hi))goto fail;
 }
 for(size_t i=0;i<m->count;i++)m->total_pages+=m->free[i].pages;
 m->free_pages=m->total_pages;return m->count!=0;
fail:m->count=m->owned_count=0;m->total_pages=m->free_pages=0;return 0;}
uint64_t phys_alloc(struct physmem*m,uint64_t pages,uint64_t align){if(m->owned_count==MAX_ALLOCATIONS||!pages||!align||(align&(align-1))||pages>UINT64_MAX/PAGE_SIZE||align>UINT64_MAX/PAGE_SIZE)return 0;uint64_t bytes=pages*PAGE_SIZE,a=align*PAGE_SIZE;for(size_t i=0;i<m->count;i++){uint64_t lo=m->free[i].base,hi=lo+m->free[i].pages*PAGE_SIZE;if(lo>UINT64_MAX-(a-1))continue;uint64_t at=(lo+a-1)&~(a-1);if(at>=hi||bytes>hi-at)continue;uint64_t end=at+bytes;if(at>lo&&end<hi){if(m->count==MAX_RANGES)continue;for(size_t j=m->count;j>i+1;j--)m->free[j]=m->free[j-1];m->free[i+1]=(struct mem_range){end,(hi-end)/PAGE_SIZE};m->count++;m->free[i].pages=(at-lo)/PAGE_SIZE;}else if(at>lo)m->free[i].pages=(at-lo)/PAGE_SIZE;else if(end<hi)m->free[i]=(struct mem_range){end,(hi-end)/PAGE_SIZE};else{for(size_t j=i+1;j<m->count;j++)m->free[j-1]=m->free[j];m->count--;}m->free_pages-=pages;m->owned[m->owned_count++]=(struct mem_range){at,pages};return at;}return 0;}

/* Exact allocation identity required. Merge adjacent free ranges before mutation. */
int phys_free(struct physmem*m,uint64_t base,uint64_t pages){size_t owner=0;while(owner<m->owned_count&&(m->owned[owner].base!=base||m->owned[owner].pages!=pages))owner++;if(owner==m->owned_count)return 0;uint64_t end=base+pages*PAGE_SIZE;size_t i=0;while(i<m->count&&m->free[i].base<base)i++;uint64_t prev=i?m->free[i-1].base+m->free[i-1].pages*PAGE_SIZE:0;if((i&&prev>base)||(i<m->count&&end>m->free[i].base))return 0;int left=i&&prev==base,right=i<m->count&&end==m->free[i].base;if(left){m->free[i-1].pages+=pages;if(right){m->free[i-1].pages+=m->free[i].pages;for(size_t j=i+1;j<m->count;j++)m->free[j-1]=m->free[j];m->count--;}}else if(right){m->free[i].base=base;m->free[i].pages+=pages;}else{if(m->count==MAX_RANGES)return 0;for(size_t j=m->count;j>i;j--)m->free[j]=m->free[j-1];m->free[i]=(struct mem_range){base,pages};m->count++;}m->owned[owner]=m->owned[--m->owned_count];m->free_pages+=pages;return 1;}
