#!/usr/bin/env python3
"""Read-only Linux hardware capability inventory. No serials, MACs or UUIDs."""
import argparse
import json
import pathlib
import re

def read(root,path):
    try:return (root/path).read_text().strip()[:256]
    except (OSError,UnicodeError):return None

def items(root,path):
    try:return sorted((root/path).iterdir())
    except OSError:return []

def hex_id(value,width):
    return value if value and re.fullmatch(r'0x[0-9a-fA-F]{'+str(width)+'}',value) else None

def inventory(root):
    pci=[]
    for d in items(root,'bus/pci/devices'):
        vendor=hex_id(read(d,'vendor'),4);device=hex_id(read(d,'device'),4);kind=hex_id(read(d,'class'),6)
        if not (vendor and device and kind):continue
        try:driver=(d/'driver').resolve(strict=True).name if (d/'driver').is_symlink() else None
        except OSError:driver=None
        pci.append({'vendor':vendor,'device':device,'class':kind,'driver':driver})
    input_buses=[]
    for d in items(root,'class/input'):
        if not re.fullmatch(r'input[0-9]+',d.name):continue
        bus=read(d,'id/bustype')
        if bus and re.fullmatch(r'[0-9a-fA-F]{4}',bus):input_buses.append(bus.lower())
    storage=[]
    for d in items(root,'class/block'):
        if re.fullmatch(r'nvme[0-9]+n[0-9]+',d.name):storage.append('NVMe')
        elif re.fullmatch(r'sd[a-z]+',d.name):storage.append('SCSI/SATA/USB')
        elif re.fullmatch(r'mmcblk[0-9]+',d.name):storage.append('MMC')
    secure=None
    for d in items(root,'firmware/efi/efivars'):
        if d.name=='SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c':
            try:
                with d.open('rb') as f:b=f.read(6)
                if len(b)==5 and b[4] in (0,1):secure=bool(b[4])
            except OSError:pass
    return {'schema':1,'manufacturer':read(root,'class/dmi/id/sys_vendor'),
            'product':read(root,'class/dmi/id/product_name'),
            'model_version':read(root,'class/dmi/id/product_version'),
            'uefi_boot':(root/'firmware/efi').is_dir(),'secure_boot':secure,
            'pci':pci,'input_buses':sorted(set(input_buses)),
            'storage_types':sorted(set(storage))}
def main():
    p=argparse.ArgumentParser(description=__doc__);p.parse_args()
    print(json.dumps(inventory(pathlib.Path('/sys')),indent=2))
if __name__=='__main__':main()
