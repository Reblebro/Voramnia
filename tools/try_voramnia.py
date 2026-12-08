#!/usr/bin/env python3
"""Graphical, disposable VM preview. No physical disk, network or host shares."""
import argparse
import hashlib
import pathlib
import shutil
import subprocess
import tempfile
from sovereignty_gate import regular, state_image

def qemu_path(path):
    # QEMU's key=value parser escapes literal commas by doubling them.
    return str(path).replace(',', ',,')

def build_command(q,image,code,nvram,state,memory):
    return [q,'-machine','q35','-accel','tcg','-cpu','max','-m',str(memory),
            '-smp','1','-display','gtk','-monitor','none','-serial','none','-nic','none','-no-reboot',
            '-drive',f'if=pflash,format=raw,readonly=on,file={qemu_path(code)}',
            '-drive',f'if=pflash,format=raw,file={qemu_path(nvram)}',
            '-drive',f'if=none,id=system,format=raw,readonly=on,file={qemu_path(image)}',
            '-device','virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1',
            '-drive',f'if=none,id=state,format=raw,cache=directsync,file={qemu_path(state)}',
            '-device','virtio-blk-pci,drive=state,disable-modern=on,vectors=0']

def digest(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--image',type=pathlib.Path,required=True)
    p.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'))
    p.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'))
    p.add_argument('--memory',type=int,default=512)
    a=p.parse_args()
    if not 128<=a.memory<=4096:p.error('memory must be 128 to 4096 MiB')
    q=shutil.which('qemu-system-x86_64')
    if not q:p.error('QEMU x86-64 with GTK display support is required')
    try:image,code,vars_=map(regular,(a.image,a.code,a.vars))
    except ValueError as e:p.error(str(e))
    original=digest(image)
    print('Disposable preview: network disabled; desktop changes are discarded on exit.')
    with tempfile.TemporaryDirectory(prefix='voramnia-preview-') as tmp:
        folder=pathlib.Path(tmp);nvram=folder/'vars.fd';state=folder/'state.img';system=folder/'system.img'
        shutil.copyfile(vars_,nvram);shutil.copyfile(image,system)
        if digest(system)!=original:raise RuntimeError('image changed during copy')
        state_image(state)
        try:return subprocess.call(build_command(q,system,code,nvram,state,a.memory))
        finally:
            if digest(image)!=original:raise RuntimeError('source image changed during preview')
if __name__=='__main__':raise SystemExit(main())
