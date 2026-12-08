#!/usr/bin/env python3
"""Stage an unsigned EFI candidate for manual inspection in an owner VM only."""
import argparse
import hashlib
import os
import pathlib
import struct
import zlib
import owner_vm as owner

LIMIT=512*1024
SECTOR=512
def stage(root,source,version):
    if len(version)!=3 or any(not isinstance(v,int) or not 0<=v<=0xffffffff for v in version):
        raise ValueError('version must contain three unsigned integers')
    source=owner.regular(source)
    with source.open('rb') as f:payload=f.read(LIMIT+1)
    if not payload or len(payload)>LIMIT:raise ValueError('payload must fit the 512 KiB mailbox')
    manifest=struct.pack('<8sHHIIIQ32s',b'VORAUP01',1,0,*version,len(payload),hashlib.sha256(payload).digest())
    with owner.workspace(root):
        disk=owner.regular(root/'state.img')
        if disk.stat().st_size!=2048*SECTOR:raise ValueError('unexpected state image size')
        with disk.open('r+b') as f:
            header=f.read(SECTOR)
            if header[:8]!=b'VORAST01' or struct.unpack_from('<Q',header,8)[0]!=2048 or zlib.crc32(header[:508])!=struct.unpack_from('<I',header,508)[0]:
                raise ValueError('not a Voramnia state image')
            # Invalidate the old mailbox first; write new metadata last.
            def sync():f.flush();os.fsync(f.fileno())
            f.seek(5*SECTOR);f.write(bytes(2*SECTOR));sync()
            f.seek(8*SECTOR);f.write(payload);f.write(bytes((-len(payload))%SECTOR));sync()
            f.seek(5*SECTOR);f.write(manifest+bytes(SECTOR-len(manifest)));sync()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root',required=True,type=pathlib.Path)
    p.add_argument('--payload',required=True,type=pathlib.Path)
    p.add_argument('--version',required=True)
    a=p.parse_args()
    try:stage(a.root.absolute(),a.payload,tuple(map(int,a.version.split('.'))))
    except (OSError,ValueError,RuntimeError) as e:p.exit(1,str(e)+'\n')
    print('Staged unsigned candidate for inspection only. No installation authorized.')
if __name__=='__main__':main()
