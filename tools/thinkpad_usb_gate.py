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
    "VORAMNIA: DESKTOP READY",
    "VORAMNIA: HARDWARE PREVIEW STORAGE DISABLED",
))
TRIAL_2 = b"VORAMNIA: THINKPAD USB TRIAL 2"
TRIAL_3 = b"VORAMNIA: THINKPAD USB TRIAL 3"
TRIAL_4 = b"VORAMNIA: THINKPAD USB TRIAL 4"
TRIAL_5 = b"VORAMNIA: THINKPAD USB TRIAL 5"
TRIAL_6 = b"VORAMNIA: THINKPAD USB TRIAL 6"
TIMER = b"VORAMNIA: TIMER IRQ VERIFIED"
PULSE = b"VORAMNIA: INPUT LOOP HEARTBEAT"
KERNEL_KEY = b"VORAMNIA: DESKTOP KEY ACCEPTED"
KERNEL_POINTER = b"VORAMNIA: DESKTOP POINTER MOVED"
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
    cmd = [qemu, "-machine", "q35,i8042=off" if interaction == "no-8042" else "q35", "-accel", "tcg", "-cpu", "max", "-m", "512",
           "-smp", "1", "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
           "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
           "-drive", f"if=pflash,format=raw,file={vars}",
           "-device", "qemu-xhci,id=usb",
           "-drive", f"if=none,id=trial,format=raw,readonly=on,file={image}",
           "-device", "usb-storage,bus=usb.0,drive=trial,removable=true,bootindex=1",
           "-serial", f"file:{serial}"]
    if interaction == "no-8042" and trial == 6:
        cmd.extend(["-device", "usb-kbd,bus=usb.0"])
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
                if interaction == "no-8042" and trial == 6 and progress == 0 and MENU in log:
                    qmp.key("n")  # Bypass the firmware desktop only to test native fallback.
                    progress += 1
                if interaction in ("diagnostic", "escape") and progress == 0 and MENU in log:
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
                if all(m in log for m in COMMON) and (PULSE if trial in (4, 5, 6) else TIMER) in log:
                    if interaction == "desktop-input":
                        if progress == 0:
                            qmp.call("screendump", filename=str(out / "before-input.ppm"))
                            qmp.key("tab")
                            progress = 1
                        if progress == 1 and KERNEL_KEY in log:
                            qmp.call("input-send-event", events=[
                                {"type":"rel","data":{"axis":"x","value":25}},
                                {"type":"rel","data":{"axis":"y","value":10}},
                            ])
                            progress = 2
                        if KERNEL_POINTER not in log:
                            time.sleep(.1)
                            continue
                        qmp.call("screendump", filename=str(out / "after-input.ppm"))
                    ready = ((TRIAL_2 in log) == (trial == 2) and
                             (TRIAL_3 in log) == (trial == 3) and
                             (TRIAL_4 in log) == (trial == 4) and
                             (TRIAL_5 in log) == (trial == 5) and
                             (TRIAL_6 in log) == (trial == 6) and
                             (trial not in (4, 5, 6) or TIMER not in log))
                    if interaction == "no-8042":
                        ready = ready and b"INPUT LOOP READY WITHOUT 8042" in log
                        ready = ready and KERNEL_KEY not in log and KERNEL_POINTER not in log
                        if ready:
                            qmp.call("screendump", filename=str(out / "no-8042-heartbeat.ppm"))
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


def gate(out, base, update, public, qemu, code, vars, update_key=None, payload_sha256=None,
         prior_image=None):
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
        if prior_image:
            shutil.copyfile(prior_image, image)
        else:
            image.write_bytes(mkimage.build((mount / usb.BOOT).read_bytes()))
        fat = f"{image}@@{mkimage.START * mkimage.S}"
        if prior_image:
            before = filehash(image)
            # Use an isolated copy of the exact shipped USB. Never refresh or
            # reconstruct the prior version before verifying and cold-booting it.
            shutil.rmtree(mount / usb.DATA)
            shutil.rmtree(mount / "EFI")
            subprocess.run(["mcopy", "-s", "-i", fat, "::/VORAMNIA", mount], check=True)
            subprocess.run(["mcopy", "-s", "-i", fat, "::/EFI", mount], check=True)
            keep.write_bytes(subprocess.check_output(["mtype", "-i", fat, "::/KEEP.TXT"]))
            prior = usb.manage(mount, "status")
            if prior not in (3, 4, 5) or filehash(image) != before:
                raise RuntimeError("Expected an unmodified and authenticated Trial 3, 4, or 5 image")
        else:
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

        if not prior_image:
            stage_fat()
            shutil.copyfile(image, out / "thinkpad-trial-factory.img")
        for step in ("prior" if prior_image else "factory", "update", "rollback"):
            if step in ("prior", "factory"):
                version = prior if prior_image else first
            elif step == "update" and update_key is not None:
                version = usb.manage(mount, "apply-pinned", update, update_key,
                                     usb.digest(usb.key(update_key)), payload_sha256)
            else:
                version = usb.manage(mount, "apply" if step == "update" else "rollback", update)
            if step != "prior":
                stage_fat()
            sha = boot(qemu, image, code, vars, out / step, version)
            receipts.append({"phase": step, "trial_version": version, "usb_image_sha256": sha,
                             "active_efi_sha256": usb.digest((mount / usb.BOOT).read_bytes())})
            if step == "update" and version in (3, 4, 5, 6):
                if version == 3:
                    shutil.copyfile(image, out / "thinkpad-trial-3-ready.img")
                boot(qemu, image, code, vars, out / "firmware-diagnostic", version, "diagnostic")
                boot(qemu, image, code, vars, out / "firmware-escape", version, "escape")
                if version in (4, 5, 6):
                    boot(qemu, image, code, vars, out / "desktop-input", version, "desktop-input")
                    boot(qemu, image, code, vars, out / "no-8042", version, "no-8042")
        expected = usb.HEADER.unpack(usb.read(update / "manifest.bin", usb.HEADER.size))[1]
        if expected not in (2, 3, 4, 5, 6):
            raise RuntimeError("The gate has no behavioral contract for this package")
        base_sha = usb.digest(usb.bundle(base, public_bytes)[2])
        prior_version = prior if prior_image else first
        if [r["trial_version"] for r in receipts] != [prior_version, expected, first] or (
                base_sha != receipts[2]["active_efi_sha256"]):
            raise RuntimeError("Expected prior build, updated build, and factory build restored")
        (out / "receipt.json").write_text(json.dumps({
            "status": "PASS", "phases": receipts, "removable_usb": True, "physical_thinkpad": False,
            "unrelated_fat_file_preserved": True, "guest_usb_writes_disabled": True,
            "firmware_input_and_exit_verified": expected in (3, 4, 5, 6),
            "desktop_keyboard_pointer_and_heartbeat_verified": expected in (4, 5, 6),
            "desktop_without_8042_heartbeat_verified": expected in (4, 5, 6),
        }, indent=2) + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "base", "update", "public", "code", "vars"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--qemu", default="qemu-system-x86_64")
    p.add_argument("--update-key", type=Path)
    p.add_argument("--payload-sha256")
    p.add_argument("--prior-image", type=Path, help="Prepared and authenticated Trial 3 or 4 USB image")
    a = p.parse_args()
    gate(a.out.resolve(), a.base.resolve(), a.update.resolve(), a.public.resolve(),
         a.qemu, a.code.resolve(), a.vars.resolve(), a.update_key, a.payload_sha256, a.prior_image)
    print("PASS: prior USB cold boot, signed in-place update, USB cold boot, factory rollback and cold boot.")


if __name__ == "__main__":
    main()
