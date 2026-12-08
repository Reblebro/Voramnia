#!/usr/bin/env python3
"""Test removable-USB cold boot, signed update, and recovery in QEMU."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

import mkimage
import thinkpad_usb as usb

COMMON = tuple(s.encode() for s in (
    "VORAMNIA: EXIT_BOOT_SERVICES OK", "VORAMNIA: PAGING OWNED",
    "VORAMNIA: DESKTOP READY", "VORAMNIA: TIMER IRQ VERIFIED",
    "VORAMNIA: HARDWARE PREVIEW STORAGE DISABLED",
))
TRIAL_2 = b"VORAMNIA: THINKPAD USB TRIAL 2"
BAD = (b"FATAL EXCEPTION", b"STATE DISK READY", b"PAGING FALLBACK", b"TIMER FALLBACK")


def filehash(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def boot(qemu, image, code, var_template, out, trial):
    out.mkdir()
    vars = out / "vars.fd"
    shutil.copyfile(var_template, vars)
    serial = out / "serial.log"
    cmd = [qemu, "-machine", "q35", "-accel", "tcg", "-cpu", "max", "-m", "512",
           "-smp", "1", "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
           "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
           "-drive", f"if=pflash,format=raw,file={vars}",
           "-device", "qemu-xhci,id=usb",
           "-drive", f"if=none,id=trial,format=raw,readonly=on,file={image}",
           "-device", "usb-storage,bus=usb.0,drive=trial,removable=true,bootindex=1",
           "-serial", f"file:{serial}"]
    (out / "command.json").write_text(json.dumps([v.replace(str(out.parent), "<evidence>") for v in cmd],
                                                       indent=2) + "\n")
    before = filehash(image)
    ready = False
    with (out / "qemu.stderr").open("wb") as error:
        proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=error)
        try:
            deadline = time.monotonic() + 45
            while proc.poll() is None and time.monotonic() < deadline:
                log = serial.read_bytes() if serial.exists() else b""
                if any(m in log for m in BAD):
                    break
                if all(m in log for m in COMMON):
                    ready = (TRIAL_2 in log) == (trial == 2)
                    break
                time.sleep(.1)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(4)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            vars.unlink()
    if not ready or before != filehash(image):
        raise RuntimeError(f"USB boot trial {trial} did not meet its exact gate; see {out}")
    return before


def gate(out, base, update, public, qemu, code, vars):
    out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(prefix="vora-usb-gate-", dir=out.parent) as t:
        scratch = Path(t)
        mount = scratch / "staging"
        mount.mkdir()
        # The production mount checks have separate host tests. For this gate the
        # same operations run in scratch, then mtools writes the same FAT USB image.
        public_bytes = usb.key(public)
        first = usb.setup(mount, base, public, usb.digest(public_bytes))
        keep = mount / "KEEP.TXT"
        keep.write_bytes(b"Voramnia gate: unrelated USB file must survive all updates.\n")
        image = scratch / "USB.img"
        image.write_bytes(mkimage.build((mount / usb.BOOT).read_bytes()))
        fat = f"{image}@@{mkimage.START * mkimage.S}"
        subprocess.run(["mcopy", "-i", fat, keep, "::/KEEP.TXT"], check=True)
        subprocess.run(["mcopy", "-s", "-i", fat, mount / usb.DATA, "::/"], check=True)
        receipts = []

        def stage_fat():
            subprocess.run(["mcopy", "-o", "-i", fat, mount / usb.BOOT, "::/EFI/BOOT/BOOTX64.EFI"], check=True)
            subprocess.run(["mcopy", "-s", "-o", "-i", fat, mount / usb.DATA, "::/"], check=True)
            actual = subprocess.check_output(["mtype", "-i", fat, "::/EFI/BOOT/BOOTX64.EFI"])
            if actual != (mount / usb.BOOT).read_bytes():
                raise RuntimeError("FAT EFI payload does not match the active signed package")
            if subprocess.check_output(["mtype", "-i", fat, "::/KEEP.TXT"]) != keep.read_bytes():
                raise RuntimeError("Unrelated USB file changed during update")

        stage_fat()
        shutil.copyfile(image, out / "thinkpad-trial-factory.img")
        for step in ("factory", "update", "rollback"):
            version = (first if step == "factory" else usb.manage(
                mount, "apply" if step == "update" else "rollback", update))
            stage_fat()
            sha = boot(qemu, image, code, vars, out / step, version)
            receipts.append({"phase": step, "trial_version": version, "usb_image_sha256": sha,
                             "active_efi_sha256": usb.digest((mount / usb.BOOT).read_bytes())})
        if [r["trial_version"] for r in receipts] != [1, 2, 1] or (
                receipts[0]["active_efi_sha256"] != receipts[2]["active_efi_sha256"]):
            raise RuntimeError("Expected baseline, updated build, and baseline restored")
        (out / "receipt.json").write_text(json.dumps({
            "status": "PASS", "phases": receipts, "removable_usb": True, "physical_thinkpad": False,
            "unrelated_fat_file_preserved": True, "guest_usb_writes_disabled": True,
        }, indent=2) + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "base", "update", "public", "code", "vars"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--qemu", default="qemu-system-x86_64")
    a = p.parse_args()
    gate(a.out.resolve(), a.base.resolve(), a.update.resolve(), a.public.resolve(),
         a.qemu, a.code.resolve(), a.vars.resolve())
    print("PASS: factory USB cold boot, signed in-place update, USB cold boot, rollback and cold boot.")


if __name__ == "__main__":
    main()
