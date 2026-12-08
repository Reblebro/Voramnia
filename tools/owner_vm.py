#!/usr/bin/env python3
"""Owner-operated local VM updates. Never installs to physical media."""
import argparse
import contextlib
import fcntl
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
from sovereignty_gate import regular,state_image
from try_voramnia import build_command,digest

MARKER='VORAMNIA_OWNER_VM_1'
LIMIT=512*1024*1024

def check_hash(value):
    if not isinstance(value,str) or not re.fullmatch(r'[0-9a-f]{64}',value):
        raise ValueError('expected an independently obtained lowercase SHA-256')
    return value

def sync_dir(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY)
    try:os.fsync(fd)
    finally:os.close(fd)

def write_record(root,current,previous):
    check_hash(current)
    if previous is not None:check_hash(previous)
    fd,name=tempfile.mkstemp(prefix='.record-',dir=root)
    try:
        with os.fdopen(fd,'w') as f:
            json.dump({'format':MARKER,'current':current,'previous':previous},f)
            f.flush();os.fsync(f.fileno())
        os.replace(name,root/'selection.json')
        sync_dir(root)
    finally:
        if os.path.exists(name):os.unlink(name)

def load_record(root):
    record=json.loads(regular(root/'selection.json').read_text())
    if not isinstance(record,dict) or record.get('format')!=MARKER:
        raise ValueError('not a Voramnia owner VM workspace')
    current=check_hash(record.get('current'))
    previous=record.get('previous')
    if previous is not None:
        check_hash(previous)
        if previous==current:raise ValueError('invalid duplicate selection')
    return current,previous

def image_path(root,sha):
    return root/'images'/(check_hash(sha)+'.img')

def verify_image(root,sha):
    image=regular(image_path(root,sha))
    if image.stat().st_size>LIMIT or digest(image)!=sha:
        raise ValueError('stored system image failed integrity check')
    return image

def stage(root,source,expected):
    expected=check_hash(expected)
    source=regular(source)
    target=image_path(root,expected)
    if target.exists() or target.is_symlink():
        return verify_image(root,expected)
    fd,name=tempfile.mkstemp(prefix='.stage-',dir=root/'images')
    try:
        h=hashlib.sha256();size=0
        with os.fdopen(fd,'wb') as out,source.open('rb') as inp:
            while True:
                chunk=inp.read(1024*1024)
                if not chunk:break
                size+=len(chunk)
                if size>LIMIT:raise ValueError('system image exceeds preview limit')
                out.write(chunk);h.update(chunk)
            if not size or h.hexdigest()!=expected:
                raise ValueError('candidate image failed integrity check')
            out.flush();os.fsync(out.fileno())
        os.replace(name,target)
        sync_dir(target.parent)
        return target
    finally:
        if os.path.exists(name):os.unlink(name)

def initialize(root,source,expected):
    # Exclusive creation: never adopt an existing directory or disk.
    root.mkdir(mode=0o700)
    (root/'images').mkdir(mode=0o700)
    (root/'lock').touch(exist_ok=False)
    stage(root,source,expected)
    state_image(root/'state.img')
    with (root/'state.img').open('rb') as f:os.fsync(f.fileno())
    write_record(root,expected,None)
    sync_dir(root.parent)

@contextlib.contextmanager
def workspace(root):
    if root.is_symlink() or not root.is_dir():raise ValueError('invalid VM directory')
    if (root/'images').is_symlink() or not (root/'images').is_dir():
        raise ValueError('invalid image directory')
    regular(root/'state.img')
    with regular(root/'lock').open('rb') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        load_record(root)
        yield

def update(root,source,expected):
    with workspace(root):
        trust=root/'update-key.der'
        if trust.exists() or trust.is_symlink():
            raise ValueError('trusted key enrolled; use signed_vm_update.py apply')
        current,previous=load_record(root)
        verify_image(root,current)
        if current==check_hash(expected):raise ValueError('already selected')
        stage(root,source,expected)
        write_record(root,expected,current)

def rollback(root):
    with workspace(root):
        current,previous=load_record(root)
        if previous is None:raise ValueError('no previous system image')
        verify_image(root,previous)
        # A damaged current image must not prevent recovery.
        write_record(root,previous,current)

def run(root,code,vars_,memory):
    if not 128<=memory<=4096:raise ValueError('memory outside supported VM range')
    q=shutil.which('qemu-system-x86_64')
    if not q:raise ValueError('QEMU is required')
    code,vars_=map(regular,(code,vars_))
    with workspace(root):
        current,_=load_record(root)
        image=verify_image(root,current)
        with tempfile.TemporaryDirectory(prefix='vora-owner-') as tmp:
            nvram=pathlib.Path(tmp)/'vars.fd'
            shutil.copyfile(vars_,nvram)
            return subprocess.call(build_command(q,image,code,nvram,regular(root/'state.img'),memory))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root',required=True,type=pathlib.Path)
    sub=p.add_subparsers(dest='operation',required=True)
    for name in ('init','update'):
        op=sub.add_parser(name)
        op.add_argument('--image',required=True,type=pathlib.Path)
        op.add_argument('--sha256',required=True)
    sub.add_parser('status');sub.add_parser('rollback')
    op=sub.add_parser('run')
    op.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'))
    op.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'))
    op.add_argument('--memory',type=int,default=512)
    a=p.parse_args();root=a.root.absolute()
    try:
        if a.operation=='init':initialize(root,a.image,a.sha256)
        elif a.operation=='update':update(root,a.image,a.sha256)
        elif a.operation=='rollback':rollback(root)
        elif a.operation=='run':return run(root,a.code,a.vars,a.memory)
        with workspace(root):
            current,previous=load_record(root)
            print(json.dumps({'current':current,'previous':previous,'state':str(root/'state.img')},indent=2))
    except (OSError,ValueError,RuntimeError) as e:p.exit(1,'Voramnia: '+str(e)+'\n')
    return 0
if __name__=='__main__':raise SystemExit(main())
