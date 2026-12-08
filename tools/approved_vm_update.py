#!/usr/bin/env python3
"""Explicit host-side apply of a signed candidate requested in Voramnia Settings."""
import argparse
import hashlib
import os
import pathlib
import struct
import tempfile
import owner_vm as owner
import signed_vm_update as signed
import offline_mailbox as mailbox

def envelope(manifest,signature):
    m=signed.read_bounded(manifest,signed.SIZE)
    s=signed.read_bounded(signature,64)
    signed.parse(m)
    if len(s)!=64:raise ValueError('invalid detached signature')
    return m+s

def stage(root,manifest,signature,version):
    data=envelope(manifest,signature)
    # Host staging is explicit. The guest can only inspect this envelope.
    with tempfile.TemporaryDirectory(prefix='vora-envelope-') as tmp:
        p=pathlib.Path(tmp)/'envelope';p.write_bytes(data)
        mailbox.stage(root,p,version)

def apply(root,image,manifest,signature):
    data=envelope(manifest,signature)
    m,s=data[:signed.SIZE],data[signed.SIZE:]
    size,expected=signed.parse(m)
    image=owner.regular(image)
    with owner.workspace(root):
        signed.verify(signed.key_bytes(root/'update-key.der'),m,s)
        current,_=owner.load_record(root)
        owner.verify_image(root,current)
        if current==expected:raise ValueError('already selected')
        if image.stat().st_size!=size:raise ValueError('candidate length mismatch')
        disk=owner.regular(root/'state.img')
        if disk.stat().st_size!=2048*512:raise ValueError('invalid state disk')
        with disk.open('r+b') as f:
            f.seek(5*512);metadata=f.read(512);request=f.read(512)
            if len(metadata)!=512 or any(metadata[64:]):raise ValueError('invalid mailbox')
            magic,arch,reserved,major,minor,patch,n,hash_=struct.unpack('<8sHHIIIQ32s',metadata[:64])
            if (magic,arch,reserved,n,hash_)!=(b'VORAUP01',1,0,len(data),hashlib.sha256(data).digest()):
                raise ValueError('mailbox differs from signed candidate')
            f.seek(8*512)
            if f.read(n)!=data:raise ValueError('mailbox content differs')
            expected_request=b'VORARQ01'+hashlib.sha256(metadata[:64]).digest()+bytes(472)
            if request!=expected_request:raise ValueError('matching guest request missing or cancelled')
            staged=owner.stage(root,image,expected)
            if staged.stat().st_size!=size:raise ValueError('staged image length mismatch')
            # Consume before activation. An interrupted apply requires fresh approval.
            f.seek(6*512);f.write(bytes(512));f.flush();os.fsync(f.fileno())
            owner.write_record(root,expected,current)
    return expected

def main():
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest='operation',required=True)
    for name in ('stage','apply'):
        a=sub.add_parser(name)
        for arg in ('root','manifest','signature'):a.add_argument('--'+arg,required=True,type=pathlib.Path)
        if name=='stage':a.add_argument('--version',required=True)
        else:a.add_argument('--image',required=True,type=pathlib.Path)
    a=p.parse_args()
    try:
        if a.operation=='stage':stage(a.root.absolute(),a.manifest,a.signature,tuple(map(int,a.version.split('.'))))
        else:print(apply(a.root.absolute(),a.image,a.manifest,a.signature))
    except (ValueError,OSError,RuntimeError) as e:p.exit(1,str(e)+'\n')
if __name__=='__main__':main()
