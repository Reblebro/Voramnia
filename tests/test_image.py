from pathlib import Path
import struct as s,zlib,sys,uuid
p=Path(sys.argv[1]).read_bytes();efi=Path(sys.argv[2]).read_bytes();S=512
u16=lambda b,o:s.unpack_from('<H',b,o)[0]
u32=lambda b,o:s.unpack_from('<I',b,o)[0]
u64=lambda b,o:s.unpack_from('<Q',b,o)[0]
assert len(p)%S==0 and p[510:512]==b'\x55\xaa' and p[450]==0xee
last=len(p)//S-1
for lba,other in [(1,last),(last,1)]:
 h=bytearray(p[lba*S:(lba+1)*S]);assert h[:8]==b'EFI PART' and u64(h,24)==lba and u64(h,32)==other
 crc=u32(h,16);h[16:20]=b'\0'*4;assert zlib.crc32(h[:u32(h,12)])==crc
 off=u64(h,72)*S;entries=p[off:off+u32(h,80)*u32(h,84)];assert zlib.crc32(entries)==u32(h,88)
 assert uuid.UUID(bytes_le=entries[:16])==uuid.UUID('c12a7328-f81f-11d2-ba4b-00a0c93ec93b')
 start,end=u64(entries,32),u64(entries,40);assert end<last and start>=34
b=p[start*S:(start+1)*S];assert b[510:]==b'\x55\xaa' and b[82:90]==b'FAT32   ' and u32(b,32)==end-start+1
assert b==p[(start+6)*S:(start+7)*S];assert u16(b,11)==512
res=u16(b,14);nf=b[16];fs=u32(b,36);data=start+res+nf*fs
assert (end-start+1-res-nf*fs)//b[13]>=65525
fat=p[(start+res)*S:(start+res+fs)*S];assert fat==p[(start+res+fs)*S:(start+res+2*fs)*S]
def cluster(c):return p[(data+c-2)*S:(data+c-1)*S]
def find(c,name):
 d=cluster(c)
 for off in range(0,len(d),32):
  e=d[off:off+32]
  if e[:11]==name:return (u16(e,20)<<16)|u16(e,26),u32(e,28)
 raise AssertionError(name)
c,_=find(u32(b,44),b'EFI        ');c,_=find(c,b'BOOT       ');c,size=find(c,b'BOOTX64 EFI');out=bytearray();visited=set()
while c<0xffffff8:
 assert c>=2 and c not in visited;visited.add(c);out+=cluster(c);c=u32(fat,c*4)&0xfffffff
assert bytes(out[:size])==efi
pe=u32(efi,0x3c);assert efi[pe:pe+4]==b'PE\0\0' and u16(efi,pe+4)==0x8664
opt=pe+24;assert u16(efi,opt)==0x20b and u16(efi,opt+68)==10 and u32(efi,opt+16)!=0
assert u32(efi,opt+112+8)==0 and u32(efi,opt+112+8+4)==0 # no imports
assert u32(efi,opt+112+5*8)!=0 and u32(efi,opt+112+5*8+4)>0 # relocatable
print('PASS: protective MBR, primary/backup GPT CRCs, ESP, mirrored FAT32, EFI directory chain, exact payload and x64 EFI PE subsystem.')
