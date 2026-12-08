#!/usr/bin/env python3
"""Test removable-USB cold boot, signed update, and recovery in QEMU."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import select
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
TRIAL_3 = b"VORAMNIA: THINKPAD USB TRIAL 3"
MENU = b"ENTER: boot  D: input diagnostics"
PROMPT = b"Press a letter on the keyboard to test input"
KEY_OK = b"Firmware keyboard: key received."
EXIT = b"Voramnia trial canceled; returning to firmware."
BAD = (b"FATAL EXCEPTION", b"STATE DISK READY", b"PAGING FALLBACK", b"TIMER FALLBACK")


def filehash(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


class Qmp:
    def __init__(self, process):
        self.proc, self.buffer, self.sequence = process, b"", 0
        if "QMP" not in self.read():
            raise RuntimeError("Missing QMP greeting")
        self.call("qmp_capabilities")

    def read(self):
        deadline = time.monotonic() + 6
        while b"\n" not in self.buffer:
            remaining = max(0, deadline - time.monotonic())
            if not select.select([self.proc.stdout], [], [], remaining)[0]:
                raise TimeoutError("QMP timeout")
            data = os.read(self.proc.stdout.fileno(), 65536)
            if not data:
                raise RuntimeError("QEMU QMP closed")
            self.buffer += data
        line, self.buffer = self.buffer.split(b"\n", 1)
        return json.loads(line)

    def call(self, command, **args):
        self.sequence += 1
        message = {"execute": command, "arguments": args, "id": self.sequence}
        self.proc.stdin.write((json.dumps(message) + "\n").encode())
        self.proc.stdin.flush()
        for _ in range(128):
            result = self.read()
            if result.get("id") == self.sequence:
                if "error" in result:
                    raise RuntimeError(str(result["error"]))
                return result["return"]
        raise RuntimeError("Too many unrelated QMP events")

    def key(self, key):
        self.call("send-key", keys=[{"type": "qcode", "data": key}], **{"hold-time": 80})


def boot(qemu, image, code, var_template, out, trial, interaction=None):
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
    if interaction:
        cmd.extend(["-qmp", "stdio"])
    (out / "command.json").write_text(json.dumps([v.replace(str(out.parent), "<evidence>") for v in cmd],
                                                       indent=2) + "\n")
    before = filehash(image)
    ready = False
    with (out / "qemu.stderr").open("wb") as error:
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE if interaction else None,
                                stdout=subprocess.PIPE if interaction else subprocess.DEVNULL, stderr=error)
        try:
            qmp = Qmp(proc) if interaction else None
            deadline = time.monotonic() + 45
            progress = 0
            while proc.poll() is None and time.monotonic() < deadline:
                log = serial.read_bytes() if serial.exists() else b""
                if any(m in log for m in BAD):
                    break
                if interaction and progress == 0 and MENU in log:
                    qmp.key("d" if interaction == "diagnostic" else "esc")
                    progress += 1
                if interaction == "diagnostic" and progress == 1 and PROMPT in log:
                    qmp.key("x")
                    progress += 1
                if interaction == "diagnostic" and progress == 2 and KEY_OK in log:
                    qmp.call("screendump", filename=str(out / "firmware-input.ppm"))
                    qmp.key("ret")
                    progress += 1
                if interaction == "escape" and EXIT in log:
                    time.sleep(.6)
                    ready = not any(m in serial.read_bytes() for m in COMMON)
                    break
                if all(m in log for m in COMMON):
                    ready = ((TRIAL_2 in log) == (trial == 2) and
                             (TRIAL_3 in log) == (trial == 3))
                    if interaction == "diagnostic":
                        ready = ready and progress == 3
                        if ready:
                            qmp.call("screendump", filename=str(out / "desktop.ppm"))
                    if interaction == "escape":
                        ready = False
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


def gate(out, base, update, public, qemu, code, vars, update_key=None, payload_sha256=None):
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
            if step == "factory":
                version = first
            elif step == "update" and update_key is not None:
                version = usb.manage(mount, "apply-pinned", update, update_key,
                                     usb.digest(usb.key(update_key)), payload_sha256)
            else:
                version = usb.manage(mount, "apply" if step == "update" else "rollback", update)
            stage_fat()
            sha = boot(qemu, image, code, vars, out / step, version)
            receipts.append({"phase": step, "trial_version": version, "usb_image_sha256": sha,
                             "active_efi_sha256": usb.digest((mount / usb.BOOT).read_bytes())})
            if step == "update" and version == 3:
                shutil.copyfile(image, out / "thinkpad-trial-3-ready.img")
                boot(qemu, image, code, vars, out / "firmware-diagnostic", version, "diagnostic")
                boot(qemu, image, code, vars, out / "firmware-escape", version, "escape")
        expected = 3 if update_key else 2
        if [r["trial_version"] for r in receipts] != [1, expected, 1] or (
                receipts[0]["active_efi_sha256"] != receipts[2]["active_efi_sha256"]):
            raise RuntimeError("Expected baseline, updated build, and baseline restored")
        (out / "receipt.json").write_text(json.dumps({
            "status": "PASS", "phases": receipts, "removable_usb": True, "physical_thinkpad": False,
            "unrelated_fat_file_preserved": True, "guest_usb_writes_disabled": True,
            "firmware_input_and_exit_verified": expected == 3,
        }, indent=2) + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "base", "update", "public", "code", "vars"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--qemu", default="qemu-system-x86_64")
    p.add_argument("--update-key", type=Path)
    p.add_argument("--payload-sha256")
    a = p.parse_args()
    gate(a.out.resolve(), a.base.resolve(), a.update.resolve(), a.public.resolve(),
         a.qemu, a.code.resolve(), a.vars.resolve(), a.update_key, a.payload_sha256)
    print("PASS: factory USB cold boot, signed in-place update, USB cold boot, rollback and cold boot.")


if __name__ == "__main__":
    main()
