#!/usr/bin/env python3
"""Build and test the signed Voramnia handoff on an isolated virtual USB."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DER_PREFIX = bytes.fromhex("302a300506032b6570032100")


def run(*words):
    subprocess.run([str(x) for x in words], cwd=ROOT, check=True)


def fixtures(out):
    with tempfile.TemporaryDirectory(prefix="voramnia-lab-key-") as tmp:
        t = Path(tmp)
        os.chmod(t, 0o700)
        pem = t / "lab.pem"
        der = out / "lab-public.der"
        run("openssl", "genpkey", "-algorithm", "ED25519", "-out", pem)
        run("openssl", "pkey", "-in", pem, "-pubout", "-outform", "DER", "-out", der)
        raw = der.read_bytes()
        if len(raw) != 44 or not raw.startswith(DER_PREFIX):
            raise RuntimeError("Unexpected test public-key encoding")
        header = out / "lab-public.h"
        header.write_text("static const unsigned char vora_lab_public_key[32]={" +
                          ",".join(f"0x{x:02x}" for x in raw[-32:]) + "};\n")
        for number in (5, 6):
            manifest, signature = t / f"{number}.manifest", t / f"{number}.sig"
            run(sys.executable, "tools/thinkpad_usb.py", "manifest", "--version", number,
                "--efi", out / "candidate.efi", "--out", manifest)
            run("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", pem,
                "-in", manifest, "-out", signature)
            (out / f"candidate-{number}.offer").write_bytes(manifest.read_bytes() + signature.read_bytes())
    return header


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--qemu", required=True)
    for path in ("code", "vars", "monocypher-dir", "out"):
        p.add_argument("--" + path, type=Path, required=True)
    a = p.parse_args()
    out, crypto = a.out.resolve(), a.monocypher_dir.resolve()
    if any(ch.isspace() for ch in str(out) + str(crypto)):
        p.error("The Makefile expects lab paths without spaces")
    if not (crypto / "src/optional/monocypher-ed25519.c").is_file():
        p.error("Use the extracted Monocypher 4.0.2 source directory")
    out.mkdir(mode=0o700)
    run("make", "USB_TRIAL=1", "LAB_CANDIDATE=1")
    shutil.copyfile(ROOT / "build/EFI/BOOT/BOOTX64.EFI", out / "candidate.efi")
    header = fixtures(out)
    run("make", "USB_TRIAL=1", "RELAY_LAB=1", "SIGNED_RELAY_LAB=1",
        f"MONOCYPHER_DIR={crypto}", f"LAB_KEY_H={header}")
    shutil.copyfile(ROOT / "build/voramnia.img", out / "launcher.img")
    run(sys.executable, "tools/uefi_relay_gate.py", "--qemu", a.qemu,
        "--image", out / "launcher.img", "--code", a.code.resolve(), "--vars", a.vars.resolve(),
        "--signed-fixtures", out, "--out", out / "qemu")
    receipt = json.loads((out / "qemu/receipt.json").read_text())
    if receipt.get("status") != "PASS" or not receipt.get("boot_once_signed_verified"):
        raise RuntimeError("Missing signed boot-once evidence")


if __name__ == "__main__":
    main()
