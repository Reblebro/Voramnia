#!/usr/bin/env python3
"""Create a fresh Voramnia user-volume container, never overwrite an existing file."""
import argparse,struct,zlib
from pathlib import Path
def volume():
    b=bytearray(263*512);b[:8]=b"VORAFS01";struct.pack_into("<III",b,8,263,16,4096)
    struct.pack_into("<I",b,508,zlib.crc32(b[:508]));return b
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("output",type=Path);a=p.parse_args()
    with a.output.open("xb") as f:f.write(volume())
