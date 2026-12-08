#!/usr/bin/env python3
"""Verify the storage-disabled native 8265 lab on a VM with no 8265 card."""
import argparse
from pathlib import Path

from thinkpad_usb_gate import boot


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("qemu", "image", "code", "vars", "out"):
        p.add_argument("--" + name, required=True, type=Path)
    a = p.parse_args()
    out = a.out.resolve()
    boot(str(a.qemu.resolve()), a.image.resolve(), a.code.resolve(),
         a.vars.resolve(), out, 5, "no-8042")
    log = (out / "serial.log").read_bytes()
    required = (
        b"VORAMNIA: EXIT_BOOT_SERVICES OK",
        b"VORAMNIA: NATIVE 8265 POST EXIT BOOT SERVICES",
        b"VORAMNIA: NATIVE 8265 PREFLIGHT 0x0000000000000001",
        b"VORAMNIA: NATIVE 8265 NO DEVICE WRITES",
        b"VORAMNIA: DESKTOP READY",
    )
    position = 0
    for marker in required:
        offset = log.find(marker, position)
        if offset < 0:
            raise RuntimeError(f"Missing or out-of-order boot marker: {marker!r}")
        position = offset + len(marker)
    print("PASS: read-only USB boot; exited EFI, refused missing 8265, and reached desktop")


if __name__ == "__main__":
    main()
