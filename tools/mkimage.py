#!/usr/bin/env python3
"""Create a deterministic GPT disk image containing an EFI System Partition.
Uses only Python's standard library; never opens a block device.
"""
import struct as s, sys, uuid, zlib
from pathlib import Path
S=512; START=2048; PART=131072; TOTAL=START+PART+2048
RES=32; NFAT=2

def put(b,off,fmt,*a): s.pack_into('<'+fmt,b,off,*a)
def guid(x): return uuid.UUID(x).bytes_le
def entry(name,attr,cluster,size=0):
    d=bytearray(32); d[:11]=name; d[11]=attr
    put(d,20,'H',cluster>>16);put(d,26,'HI',cluster&65535,size)
    put(d,16,'H',0x5c7e);put(d,24,'H',0x5c7e) # 2026-03-30, deterministic
    return d

def build(efi, test_firmware=None):
    if not efi.startswith(b'MZ'): raise ValueError('Not a PE image')
    disk=bytearray(TOTAL*S)
    def sector(lba,data): disk[lba*S:lba*S+len(data)]=data
    mbr=bytearray(S);mbr[446:462]=bytes([0,0,2,0,0xee,0xff,0xff,0xff])+s.pack('<II',1,TOTAL-1);mbr[510:512]=b'\x55\xaa';sector(0,mbr)
    entries=bytearray(128*128)
    entries[:16]=guid('c12a7328-f81f-11d2-ba4b-00a0c93ec93b');entries[16:32]=guid('7541027e-6068-4ef1-8aab-0b1d1fce0001');put(entries,32,'QQQ',START,START+PART-1,0)
    name='Voramnia EFI System'.encode('utf-16le');entries[56:56+len(name)]=name
    ecrc=zlib.crc32(entries);backup=TOTAL-1;secondary=backup-32
    def gpt(current,other,array):
        h=bytearray(S);h[:8]=b'EFI PART';put(h,8,'IIIIQQQQ',0x10000,92,0,0,current,other,34,secondary-1);h[56:72]=guid('7541027e-6068-4ef1-8aab-0b1d1fce0000');put(h,72,'QIII',array,128,128,ecrc);put(h,16,'I',zlib.crc32(h[:92]));return h
    sector(1,gpt(1,backup,2));sector(2,entries);sector(secondary,entries);sector(backup,gpt(backup,1,secondary))
    fat_sectors=1
    while fat_sectors*128 < PART-RES-NFAT*fat_sectors+2: fat_sectors+=1
    nclusters=PART-RES-NFAT*fat_sectors
    assert 65525<=nclusters<0x0ffffff5
    nfile=(len(efi)+S-1)//S;assert nfile+3<nclusters
    # Optional, isolated OVMF fixture asset. Ordinary images remain identical.
    dcluster=5+nfile
    fwclusters=(len(test_firmware)+S-1)//S if test_firmware else 0
    if test_firmware and (len(test_firmware)>3_000_000 or dcluster+fwclusters>=nclusters):
        raise ValueError('Firmware fixture does not fit')
    taken=1+fwclusters if test_firmware else 0
    boot=bytearray(S);boot[:3]=b'\xeb\x58\x90';boot[3:11]=b'VORAMNIA'
    put(boot,11,'HBHBHHBHHHII',S,1,RES,NFAT,0,0,0xf8,0,63,255,START,PART)
    put(boot,36,'IHHIHH',fat_sectors,0,0,2,1,6);boot[64:67]=b'\x80\x00\x29';put(boot,67,'I',0x4e41524f);boot[71:82]=b'VORAMNIA   ';boot[82:90]=b'FAT32   ';boot[510:512]=b'\x55\xaa';sector(START,boot);sector(START+6,boot)
    fs=bytearray(S);put(fs,0,'I',0x41615252);put(fs,484,'III',0x61417272,nclusters-3-nfile-taken,5+nfile+taken);put(fs,508,'I',0xaa550000);sector(START+1,fs);sector(START+7,fs)
    fat=bytearray(fat_sectors*S)
    for i,val in enumerate([0xffffff8,0xfffffff,0xfffffff,0xfffffff,0xfffffff]): put(fat,i*4,'I',val)
    for i in range(5,5+nfile):put(fat,i*4,'I',i+1 if i<4+nfile else 0xfffffff)
    if test_firmware:
        put(fat,dcluster*4,'I',0xfffffff)
        for i in range(dcluster+1,dcluster+1+fwclusters):
            put(fat,i*4,'I',i+1 if i<dcluster+fwclusters else 0xfffffff)
    for i in range(NFAT):sector(START+RES+i*fat_sectors,fat)
    data=START+RES+NFAT*fat_sectors
    def cl(c,d):sector(data+c-2,d)
    root=entry(b'VORAMNIA   ',8,0)+entry(b'EFI        ',16,3)
    if test_firmware: root+=entry(b'VORAMNIA   ',16,dcluster)
    cl(2,root)
    cl(3,entry(b'.          ',16,3)+entry(b'..         ',16,0)+entry(b'BOOT       ',16,4))
    cl(4,entry(b'.          ',16,4)+entry(b'..         ',16,3)+entry(b'BOOTX64 EFI',32,5,len(efi)))
    cl(5,efi)
    if test_firmware:
        cl(dcluster,entry(b'.          ',16,dcluster)+entry(b'..         ',16,0)+
           entry(b'FW8265  BIN',32,dcluster+1,len(test_firmware)))
        cl(dcluster+1,test_firmware)
    return disk
if __name__=='__main__':
    src,dest=map(Path,sys.argv[1:]); assert not dest.is_block_device() and not dest.is_char_device(), 'refusing device path'
    dest.write_bytes(build(src.read_bytes()));print(f'GPT image: {dest} ({dest.stat().st_size} bytes)')
