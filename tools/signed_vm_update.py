#!/usr/bin/env python3
"""Explicit owner-approved, signed local VM image updates. No physical disks."""
import argparse
import hashlib
import os
import pathlib
import shutil
import struct
import subprocess
import tempfile
import owner_vm as owner

MAGIC=b'VORAVM01'
FORMAT='<8sHHQ32s'
SIZE=struct.calcsize(FORMAT)
ED25519_PREFIX=bytes.fromhex('302a300506032b6570032100')

def read_bounded(path,limit):
    with owner.regular(path).open('rb') as f:data=f.read(limit+1)
    if len(data)>limit:raise ValueError('input exceeds expected limit')
    return data

def key_bytes(path):
    data=read_bounded(path,44)
    if len(data)!=44 or not data.startswith(ED25519_PREFIX):
        raise ValueError('expected canonical Ed25519 public key DER')
    return data

def openssl(*args):
    exe=shutil.which('openssl')
    if not exe:raise ValueError('OpenSSL is required')
    result=subprocess.run([exe,*map(str,args)],capture_output=True,timeout=20)
    if result.returncode:raise ValueError('OpenSSL operation failed')
    return result.stdout

def manifest_for(image):
    image=owner.regular(image)
    size=image.stat().st_size
    if not 0<size<=owner.LIMIT:raise ValueError('invalid image size')
    return struct.pack(FORMAT,MAGIC,1,0,size,bytes.fromhex(owner.digest(image)))

def parse(data):
    if len(data)!=SIZE:raise ValueError('invalid signed manifest length')
    magic,arch,reserved,size,digest=struct.unpack(FORMAT,data)
    if magic!=MAGIC or arch!=1 or reserved or not 0<size<=owner.LIMIT or not any(digest):
        raise ValueError('invalid signed image metadata')
    return size,digest.hex()

def enroll(root,public,expected_fingerprint):
    data=key_bytes(public)
    if hashlib.sha256(data).hexdigest()!=owner.check_hash(expected_fingerprint):
        raise ValueError('public key fingerprint mismatch')
    with owner.workspace(root):
        # One explicit enrollment per workspace. Never silently replace a key.
        target=root/'update-key.der'
        with target.open('xb') as f:
            f.write(data);f.flush();os.fsync(f.fileno())
        owner.sync_dir(root)

def verify(key,manifest,signature):
    if len(signature)!=64:raise ValueError('invalid Ed25519 signature length')
    with tempfile.TemporaryDirectory(prefix='vora-signature-') as tmp:
        t=pathlib.Path(tmp)
        for name,data in [('key.der',key),('manifest',manifest),('signature',signature)]:
            (t/name).write_bytes(data)
        openssl('pkeyutl','-verify','-pubin','-keyform','DER','-inkey',t/'key.der',
                '-rawin','-in',t/'manifest','-sigfile',t/'signature')

def apply(root,image,manifest_path,signature_path):
    manifest=read_bounded(manifest_path,SIZE)
    size,expected=parse(manifest)
    signature=read_bounded(signature_path,64)
    image=owner.regular(image)
    with owner.workspace(root):
        key=key_bytes(root/'update-key.der')
        verify(key,manifest,signature)
        current,_=owner.load_record(root)
        owner.verify_image(root,current)
        if current==expected:raise ValueError('already selected')
        if image.stat().st_size!=size:raise ValueError('candidate length mismatch')
        staged=owner.stage(root,image,expected)
        if staged.stat().st_size!=size:raise ValueError('staged length mismatch')
        owner.write_record(root,expected,current)
    return expected

def main():
    p=argparse.ArgumentParser(description=__doc__)
    s=p.add_subparsers(dest='command',required=True)
    m=s.add_parser('manifest')
    m.add_argument('--image',required=True,type=pathlib.Path)
    m.add_argument('--out',required=True,type=pathlib.Path)
    e=s.add_parser('enroll');e.add_argument('--root',required=True,type=pathlib.Path)
    e.add_argument('--public-key',required=True,type=pathlib.Path)
    e.add_argument('--fingerprint',required=True)
    a=s.add_parser('apply');a.add_argument('--root',required=True,type=pathlib.Path)
    for name in ('image','manifest','signature'):a.add_argument('--'+name,required=True,type=pathlib.Path)
    args=p.parse_args()
    try:
        if args.command=='manifest':
            data=manifest_for(args.image)
            with args.out.open('xb') as f:f.write(data)
        elif args.command=='enroll':enroll(args.root.absolute(),args.public_key,args.fingerprint)
        else:print(apply(args.root.absolute(),args.image,args.manifest,args.signature))
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as exc:p.exit(1,str(exc)+'\n')
if __name__=='__main__':main()
