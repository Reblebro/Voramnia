#!/usr/bin/env python3
"""Apply the signed one-boot Intel 8265 INIT trial to the Voramnia USB."""
import argparse
import base64
import ctypes
import lzma
import os
import re
from pathlib import Path
import subprocess
import sys
from urllib.request import urlopen

import thinkpad_usb as usb
from thinkpad_trial4 import locate_trial_usb

SIZE = 2432528
SHA = "1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56"
ASSET = "iwlwifi-8265-36.ucode"
DEST = "FW8265.BIN"
OFFICIAL = ("https://kernel.googlesource.com/pub/scm/linux/kernel/git/firmware/linux-firmware/"
            "+/refs/tags/20251021/intel/iwlwifi/iwlwifi-8265-36.ucode?format=TEXT")
HOSTS = (Path("/usr/lib/firmware/intel/iwlwifi"), Path("/usr/lib/firmware"),
         Path("/lib/firmware/intel/iwlwifi"), Path("/lib/firmware"))
CONFIRM = "UPDATE"


def verified(blob):
    if len(blob) != SIZE or usb.digest(blob) != SHA:
        raise ValueError("This is not the exact approved Intel 8265 firmware.")
    return blob


def local_firmware(path):
    binary = usb.read(path, SIZE + 65536)
    if path.suffix == ".zst":
        z = ctypes.CDLL("libzstd.so.1")
        z.ZSTD_decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t,
                                     ctypes.c_char_p, ctypes.c_size_t]
        z.ZSTD_decompress.restype = ctypes.c_size_t
        out = ctypes.create_string_buffer(SIZE)
        if z.ZSTD_decompress(out, SIZE, binary, len(binary)) != SIZE:
            raise ValueError("Unexpected size of the compressed Intel firmware.")
        binary = out.raw
    elif path.suffix == ".xz":
        decoder = lzma.LZMADecompressor(format=lzma.FORMAT_XZ, memlimit=64 * 1024 * 1024)
        binary = decoder.decompress(binary, max_length=SIZE + 1)
        if not decoder.eof or decoder.unused_data:
            raise ValueError("Unexpected size of the compressed Intel firmware.")
    return verified(binary)


def fetch_firmware(fetch=urlopen):
    # Gitiles returns the binary in base64. Read only the bounded fixed
    # object and never take another URL or checksum from that response.
    n = ((SIZE + 2) // 3) * 4
    with fetch(OFFICIAL, timeout=30) as f:
        if hasattr(f, "geturl") and f.geturl() != OFFICIAL:
            raise ValueError("Unexpected firmware download redirect.")
        data = f.read(n + 3)
    if len(data) > n + 2:
        raise ValueError("Unexpected size of the Intel firmware download.")
    return verified(base64.b64decode(data.rstrip(b"\r\n"), validate=True))


def choose_firmware(root, chosen, fetch, tell):
    current = root / DEST
    if os.path.lexists(current):
        return verified(usb.read(current, SIZE))
    if chosen is not None:
        return local_firmware(chosen)
    for folder in HOSTS:
        for suffix in ("", ".zst", ".xz"):
            try:
                return local_firmware(folder / (ASSET + suffix))
            except (OSError, ValueError, lzma.LZMAError):
                pass
    tell("The pinned firmware isn't installed locally. Fetching it from the public linux-firmware archive.")
    return fetch_firmware(fetch)


def run(kit, status_only, chosen, *, key_hash, efi_hash, prior=13, target=14,
        ask=input, tell=print, fetch=urlopen, prior_efi_hash=None):
    if (prior, target) not in ((13, 14), (14, 15), (15, 16), (16, 17), (17, 18)):
        raise ValueError("Unsupported 8265 trial update.")
    if target >= 18 and not re.fullmatch(r"[0-9a-f]{64}", prior_efi_hash or ""):
        raise ValueError("This update needs the pinned signed predecessor.")
    expected = (prior, prior_efi_hash) if prior_efi_hash else None
    mount = locate_trial_usb()
    medium = mount.stat().st_dev
    version = usb.manage(mount, "status")
    tell(f"Voramnia USB: {mount} | active Trial {version}")
    root = usb.folder(mount / usb.DATA)
    if version == target:
        verified(usb.read(root / DEST, SIZE))
        tell(f"Trial {target} and its firmware are already verified. No changes.")
        return False
    if status_only:
        return False
    if version != prior:
        raise ValueError(f"This installer expects signed Trial {prior} to be active. No update applied.")
    if expected is not None:
        usb.manage(mount, "status", expected_active=expected)
    public = kit / f"TRIAL-{target}-KEY.DER"
    payload = kit / f"{target:02d}-update"
    key = usb.key(public)
    if usb.digest(key) != key_hash or usb.bundle(payload, key)[:2] != (target, efi_hash):
        raise ValueError(f"Trial {target}'s signing key or signed package did not match.")
    if ask(f"Type UPDATE to put Trial {target} and its verified Intel firmware on that USB: ") != CONFIRM:
        tell("Canceled. No update applied.")
        return False
    data = choose_firmware(root, chosen, fetch, tell)
    if locate_trial_usb() != mount or mount.stat().st_dev != medium or usb.manage(mount, "status") != prior:
        raise ValueError("The mounted trial USB changed. No update applied.")
    with usb.lock(usb.folder(mount / usb.DATA)):
        if locate_trial_usb() != mount or mount.stat().st_dev != medium:
            raise ValueError("The mounted trial USB changed. No update applied.")
        if os.path.lexists(root / DEST):
            verified(usb.read(root / DEST, SIZE))
        else:
            usb.write_atomically(root / DEST, data)
        verified(usb.read(root / DEST, SIZE))
    if locate_trial_usb() != mount or mount.stat().st_dev != medium or usb.manage(mount, "status") != prior:
        raise ValueError("The USB changed after staging its firmware. The boot file was not updated.")
    installed = usb.manage(mount, "apply-pinned", payload, public, key_hash, efi_hash, expected_active=expected)
    if installed != target or usb.manage(mount, "status") != target:
        raise ValueError(f"Trial {target} could not be confirmed; do not reboot into the USB yet.")
    verified(usb.read(root / DEST, SIZE))
    tell(f"Trial {target} verified. Safely eject the USB. On restart, press F12, select the USB, then T and Y.")
    return True


def main(key=None, efi=None, *, prior=13, target=14, prior_efi_hash=None):
    if key is None or efi is None:
        from trial14_pin import KEY as key, EFI as efi
    parser = argparse.ArgumentParser(description=f"Apply signed Voramnia Trial {target} to the USB.")
    parser.add_argument("--status", action="store_true", help="Inspect without applying the update")
    parser.add_argument("--firmware", type=Path, help="Use this exact local Intel firmware file")
    args = parser.parse_args()
    try:
        if os.geteuid() == 0:
            raise ValueError("Use a normal Pop!_OS terminal without sudo.")
        if not args.status and not sys.stdin.isatty():
            raise ValueError("Use an interactive terminal so you can confirm the USB.")
        run(Path(__file__).resolve().parent, args.status, args.firmware,
            key_hash=key, efi_hash=efi, prior=prior, target=target, prior_efi_hash=prior_efi_hash)
    except (OSError, ValueError, subprocess.SubprocessError, KeyError, EOFError, lzma.LZMAError) as err:
        parser.exit(1, f"Voramnia USB: {err}\n")


if __name__ == "__main__":
    main()
