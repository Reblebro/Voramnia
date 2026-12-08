#include "report_qr.h"
enum { N=REPORT_QR_SIDE, DATA=80, ECC=20, TOTAL=DATA+ECC, FIXED=2 };
static void place(struct report_qr*q,int x,int y,int dark){
 if(x>=0&&y>=0&&x<N&&y<N)q->cells[y][x]=(uint8_t)(FIXED|!!dark);
}
static int absolute(int v){return v<0?-v:v;}
static void finder(struct report_qr*q,int x,int y){
 for(int dy=-4;dy<=4;dy++)for(int dx=-4;dx<=4;dx++){
  int d=absolute(dx)>absolute(dy)?absolute(dx):absolute(dy);
  place(q,x+dx,y+dy,d!=2&&d!=4);
 }
}
static void setup(struct report_qr*q){
 for(int y=0;y<N;y++)for(int x=0;x<N;x++)q->cells[y][x]=0;
 for(int i=0;i<N;i++){place(q,6,i,i%2==0);place(q,i,6,i%2==0);}
 finder(q,3,3);finder(q,N-4,3);finder(q,3,N-4);
 for(int dy=-2;dy<=2;dy++)for(int dx=-2;dx<=2;dx++){
  int d=absolute(dx)>absolute(dy)?absolute(dx):absolute(dy);
  place(q,26+dx,26+dy,d!=1);
 }
 const unsigned format=0x77c4; /* L and mask 0 with BCH and format XOR. */
 for(int i=0;i<=5;i++)place(q,8,i,(format>>i)&1);
 place(q,8,7,(format>>6)&1);place(q,8,8,(format>>7)&1);
 place(q,7,8,(format>>8)&1);
 for(int i=9;i<15;i++)place(q,14-i,8,(format>>i)&1);
 for(int i=0;i<8;i++)place(q,N-1-i,8,(format>>i)&1);
 for(int i=8;i<15;i++)place(q,8,N-15+i,(format>>i)&1);
 place(q,8,N-8,1);
}
static void bits(uint8_t*out,unsigned*offset,unsigned value,unsigned count){
 while(count){unsigned pos=(*offset)++;out[pos/8]|=((value>>(--count))&1)<<(7-pos%8);}
}
static uint8_t mul(uint8_t a,uint8_t b){
 uint8_t x=0;
 for(unsigned i=0;i<8;i++){if(b&1)x^=a;a=(uint8_t)((a<<1)^((a&0x80)?0x1d:0));b>>=1;}
 return x;
}
static void parity(uint8_t*w){
 uint8_t divisor[ECC]={0};divisor[ECC-1]=1;
 uint8_t root=1;
 for(unsigned i=0;i<ECC;i++){
  for(unsigned j=0;j<ECC;j++)
   divisor[j]=mul(divisor[j],root)^(j+1<ECC?divisor[j+1]:0);
  root=mul(root,2);
 }
 for(unsigned i=0;i<DATA;i++){
  uint8_t lead=w[i]^w[DATA];
  for(unsigned j=0;j<ECC;j++)
   w[DATA+j]=(j+1<ECC?w[DATA+j+1]:0)^mul(divisor[j],lead);
 }
}
int report_qr_encode(struct report_qr*q,const char*text,size_t len){
 if(!q||!text||!len||len>REPORT_QR_CAPACITY)return 0;
 uint8_t words[TOTAL];for(unsigned i=0;i<TOTAL;i++)words[i]=0;
 unsigned b=0;bits(words,&b,4,4);bits(words,&b,(unsigned)len,8);
 for(size_t i=0;i<len;i++)bits(words,&b,(unsigned char)text[i],8);
 bits(words,&b,0,4); /* Exact capacity leaves at least this much. */
 for(unsigned i=b/8;i<DATA;i++)words[i]=((i-b/8)&1)?0x11:0xec;
 parity(words);
 setup(q);
 b=0;
 for(int right=N-1;right>=1;right-=2){
  if(right==6)right=5;
  int upward=((right+1)&2)==0;
  for(int j=0;j<N;j++)for(int c=0;c<2;c++){
   int x=right-c,y=upward?N-1-j:j;
   if(q->cells[y][x]&FIXED)continue;
   unsigned bit=b<TOTAL*8?(words[b/8]>>(7-b%8))&1:0;
   q->cells[y][x]=(uint8_t)(bit^((x+y)%2==0));
   b++;
  }
 }
 return b==TOTAL*8+7;
}
