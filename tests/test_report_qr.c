#include "report_qr.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(int argc,char**argv){
 struct report_qr qr;
 assert(!report_qr_encode(&qr,"",0));
 assert(!report_qr_encode(&qr,"x",79));
 const char*payload=argc>1?argv[1]:"VORA5 RSDP=1 FADT=1 PS2=0 EFIKEY=1 EFIPTR=0 KEY=0 MOUSE=0 USB=1 NET=0";
 assert(report_qr_encode(&qr,payload,strlen(payload)));
 enum { SCALE=6,BORDER=4,DIM=(REPORT_QR_SIDE+BORDER*2)*SCALE };
 printf("P5\n%d %d\n255\n",DIM,DIM);
 for(int y=0;y<DIM;y++)for(int x=0;x<DIM;x++){
  int r=y/SCALE-BORDER,c=x/SCALE-BORDER;
  putchar(r>=0&&r<REPORT_QR_SIDE&&c>=0&&c<REPORT_QR_SIDE&&(qr.cells[r][c]&1)?0:255);
 }
 return 0;
}
