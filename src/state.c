#include "state.h"
static const unsigned char magic[8]={'V','O','R','A','S','T','0','1'};
static const unsigned char record[8]={'V','O','R','A','L','Y','0','1'};
static uint64_t get(const unsigned char*p,unsigned n){uint64_t x=0;for(unsigned i=0;i<n;i++)x|=(uint64_t)p[i]<<(8*i);return x;}
static void put(unsigned char*p,uint64_t x,unsigned n){for(unsigned i=0;i<n;i++)p[i]=(unsigned char)(x>>(8*i));}
static uint32_t crc(const unsigned char*p,unsigned n){uint32_t c=~0u;for(unsigned i=0;i<n;i++){c^=p[i];for(unsigned j=0;j<8;j++)c=(c>>1)^((0u-(c&1))&0xedb88320u);}return ~c;}
static void init(unsigned char*p,const unsigned char*m){for(unsigned i=0;i<STATE_SECTOR;i++)p[i]=0;for(unsigned i=0;i<8;i++)p[i]=m[i];}
static int valid(const unsigned char*p,const unsigned char*m){for(unsigned i=0;i<8;i++)if(p[i]!=m[i])return 0;return get(p+508,4)==crc(p,508);}
void state_format_header(unsigned char p[STATE_SECTOR]){init(p,magic);put(p+8,STATE_DISK_SECTORS,8);put(p+508,crc(p,508),4);}
static int decode(const unsigned char*p,struct state_layout*l){if(!valid(p,record))return 0;uint64_t g=get(p+8,8);unsigned selected=(unsigned)get(p+16,4),step=(unsigned)get(p+20,4);if(!g||selected>=ICON_COUNT||(step!=1&&step!=16))return 0;for(unsigned i=0;i<ICON_COUNT;i++){uint64_t x=get(p+24+8*i,4),y=get(p+28+8*i,4);if(x>16384||y>16384)return 0;l->icons[i]=(struct icon){(int)x,(int)y};}l->appearance=vora_presets[0];if(p[64]=='V'&&p[65]=='A'&&p[66]=='P'&&p[67]=='1'){vora_appearance a={p[68],p[69],p[70],p[71],p[72],p[73]};if(!vora_appearance_valid(a))return 0;l->appearance=a;}l->generation=g;l->selected=selected;l->step=step;return 1;}
static int scan(const struct state_io*io,struct state_layout*l,int*slot){unsigned char p[STATE_SECTOR];struct state_layout a,b;if(!io||!io->read||!io->read(io->ctx,0,p)||!valid(p,magic)||get(p+8,8)!=STATE_DISK_SECTORS)return -1;if(!io->read(io->ctx,1,p))return -1;int va=decode(p,&a);if(!io->read(io->ctx,2,p))return -1;int vb=decode(p,&b);if(!va&&!vb){*slot=0;return 0;}if(va&&vb&&a.generation==b.generation)return -1;*slot=va&&(!vb||a.generation>b.generation)?1:2;const struct state_layout*s=*slot==1?&a:&b;l->generation=s->generation;l->selected=s->selected;l->step=s->step;l->appearance=s->appearance;for(unsigned i=0;i<ICON_COUNT;i++)l->icons[i]=s->icons[i];return 1;}
int state_load(const struct state_io*io,struct state_layout*l){int slot;return scan(io,l,&slot);}
int state_save(const struct state_io*io,const struct desktop*d,uint64_t*generation){struct state_layout prior;int slot;int r=scan(io,&prior,&slot);if(r<0||!io->write||!io->flush||!d||d->selected<0||d->selected>=ICON_COUNT||(d->step!=1&&d->step!=16)||!vora_appearance_valid(d->appearance))return -1;uint64_t g=r?prior.generation:0;if(g==UINT64_MAX)return -1;unsigned char p[STATE_SECTOR];init(p,record);put(p+8,g+1,8);put(p+16,(unsigned)d->selected,4);put(p+20,(unsigned)d->step,4);for(unsigned i=0;i<ICON_COUNT;i++){int x=d->preferred[i].x,y=d->preferred[i].y;if(x<0||x>16384||y<0||y>16384)return -1;put(p+24+8*i,(unsigned)x,4);put(p+28+8*i,(unsigned)y,4);}p[64]='V';p[65]='A';p[66]='P';p[67]='1';p[68]=(unsigned char)d->appearance.palette;p[69]=(unsigned char)d->appearance.wallpaper;p[70]=(unsigned char)d->appearance.icon_size;p[71]=(unsigned char)d->appearance.tile;p[72]=(unsigned char)d->appearance.labels;p[73]=(unsigned char)d->appearance.text_scale;put(p+508,crc(p,508),4);unsigned target=slot==1?2:1;if(!io->write(io->ctx,target,p)||!io->flush(io->ctx))return -1;unsigned char check[STATE_SECTOR];if(!io->read(io->ctx,target,check))return -1;for(unsigned i=0;i<STATE_SECTOR;i++)if(check[i]!=p[i])return -1;if(generation)*generation=g+1;return 1;}
void state_apply(struct desktop*d,const struct state_layout*l){for(unsigned i=0;i<ICON_COUNT;i++)d->preferred[i]=l->icons[i];d->selected=(int)l->selected;d->step=(int)l->step;d->appearance=l->appearance;d->appearance_draft=l->appearance;d->appearance_revision++;desktop_resize(d,d->w,d->h);}

static const unsigned char note_magic[8]={'V','O','R','A','N','T','0','1'};
static int note_valid_text(const struct note*n){
 if(!n||n->length>NOTE_CAPACITY)return 0;
 for(unsigned i=0;i<n->length;i++){unsigned char c=(unsigned char)n->text[i];if(c!='\n'&&(c<32||c>126))return 0;}
 return 1;
}
static int note_decode(const unsigned char*p,struct note*n,uint64_t*g){
 if(!valid(p,note_magic))return 0;
 uint64_t gen=get(p+8,8),len=get(p+16,4);
 if(!gen||len>NOTE_CAPACITY)return 0;
 n->length=(unsigned)len;
 for(unsigned i=0;i<n->length;i++)n->text[i]=(char)p[20+i];
 n->text[n->length]=0;
 if(!note_valid_text(n))return 0;
 *g=gen;return 1;
}
static int note_scan(const struct state_io*io,struct note*n,uint64_t*g,unsigned*slot){
 unsigned char p[STATE_SECTOR];struct note a,b;uint64_t ga=0,gb=0;
 if(!io||!io->read||!io->read(io->ctx,0,p)||!valid(p,magic)||get(p+8,8)!=STATE_DISK_SECTORS)return -1;
 if(!io->read(io->ctx,3,p))return -1;
 int va=note_decode(p,&a,&ga);
 if(!io->read(io->ctx,4,p))return -1;
 int vb=note_decode(p,&b,&gb);
 if(!va&&!vb){*slot=0;*g=0;n->length=0;n->text[0]=0;return 0;}
 if(va&&vb&&ga==gb)return -1;
 *slot=va&&(!vb||ga>gb)?3:4;
 const struct note*s=*slot==3?&a:&b;
 *g=*slot==3?ga:gb;n->length=s->length;
 for(unsigned i=0;i<=s->length;i++)n->text[i]=s->text[i];
 return 1;
}
int state_note_load(const struct state_io*io,struct note*n,uint64_t*g){
 if(!n||!g)return -1;
 unsigned slot;return note_scan(io,n,g,&slot);
}
int state_note_save(const struct state_io*io,const struct note*n,uint64_t*g){
 if(!note_valid_text(n))return -1;
 struct note prior;uint64_t generation;unsigned slot;
 int r=note_scan(io,&prior,&generation,&slot);
 if(r<0||generation==UINT64_MAX||!io->write||!io->flush)return -1;
 unsigned char p[STATE_SECTOR],check[STATE_SECTOR];
 init(p,note_magic);put(p+8,generation+1,8);put(p+16,n->length,4);
 for(unsigned i=0;i<n->length;i++)p[20+i]=(unsigned char)n->text[i];
 put(p+508,crc(p,508),4);
 unsigned target=slot==3?4:3;
 if(!io->write(io->ctx,target,p)||!io->flush(io->ctx)||!io->read(io->ctx,target,check))return -1;
 for(unsigned i=0;i<STATE_SECTOR;i++)if(p[i]!=check[i])return -1;
 if(g)*g=generation+1;
 return 1;
}
