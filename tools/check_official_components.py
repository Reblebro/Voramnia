#!/usr/bin/env python3
"""Static release-component preflight; not hardware or boot validation.
Checks exact canonical sources and artwork in a proposed current OS source tree.
A release must additionally pass guest and hardware gates."""
import argparse,hashlib,json
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
def check(candidate):
    manifest=json.loads((ROOT/"official-components.json").read_text())
    errors=[]
    for path,digest in manifest["approved_assets"].items():
        p=candidate/path
        if not p.is_file() or hashlib.sha256(p.read_bytes()).hexdigest()!=digest:errors.append("Missing or changed approved icon: "+path)
    for path,digest in manifest["required_sources"].items():
        p=candidate/path
        if not p.is_file():
            errors.append("Missing required component: "+path);continue
        b=p.read_bytes()
        if hashlib.sha256(b"blob "+str(len(b)).encode()+b"\0"+b).hexdigest()!=digest:errors.append("Component revision differs; revalidate and update manifest: "+path)
    for path,tokens in {
        "Makefile":["moros_ui","moros_native","appearance","owner_icons","file_manager","files"],
        "src/desktop.h":["moros_ui","vora_appearance"],
        "src/desktop.c":["moros_ui_init","MOROS","appearance"],
        "src/graphics.c":["moros_ui_draw","owner_moros","owner_naroth","owner_aether","appearance"],
        "src/kernel.c":["fm_bind","vf_mount","vf_save"],
    }.items():
        p=candidate/path
        if not p.is_file():errors.append("Missing OS integration file: "+path);continue
        s=p.read_text()
        for token in tokens:
            if token not in s:errors.append("Missing integration anchor "+path+": "+token)
    if errors:raise SystemExit("\n".join(errors))
    print("PASS: required source and approved artwork preflight. Boot and physical release tests still required.")
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("candidate",type=Path);check(p.parse_args().candidate)
