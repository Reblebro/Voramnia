#!/usr/bin/env python3
"""Mandatory, deterministic build-time conversion of approved 64px icons.
No runtime decoder or generated substitute. Refuse altered source art."""
from pathlib import Path
import argparse,hashlib,json
from PIL import Image
ROOT=Path(__file__).resolve().parent.parent
def build(out):
    manifest=json.loads((ROOT/"assets/approved-icons.json").read_text())
    lines=["/* Generated from exact owner-approved PNGs. */","#ifndef VORA_OWNER_ICONS_H","#define VORA_OWNER_ICONS_H","#define MOROS_OWNER_ICONS 1"]
    for name in ("moros","naroth","aether"):
        filename=name+"-64.png";p=ROOT/"assets"/filename
        if hashlib.sha256(p.read_bytes()).hexdigest()!=manifest[filename]:raise ValueError("Approved icon hash mismatch: "+filename)
        with Image.open(p) as im:
            if im.size!=(64,64):raise ValueError("Approved icon must be 64x64")
            data=[f"0x{a:02x}{r:02x}{g:02x}{b:02x}u" for r,g,b,a in im.convert("RGBA").getdata()]
        lines.append("static const uint32_t owner_"+name+"[4096]={")
        lines.extend(",".join(data[i:i+16])+"," for i in range(0,len(data),16))
        lines.append("};")
    lines.append("#endif")
    out.parent.mkdir(parents=True,exist_ok=True)
    out.write_text("\n".join(lines)+"\n")
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("out",type=Path);build(p.parse_args().out)
