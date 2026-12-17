#!/usr/bin/env python3
"""Boot the real Lab 43 and Lab 42 images in QEMU/OVMF with a signed USB fixture.

The harness builds disposable FAT32 USB images, drives the real UEFI screens
with QMP keys, captures serial/screens/QR, and snapshots the virtual disk
before and after each owner action. It never opens a host block device.
"""
import argparse
import hashlib
import json
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import uuid
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import thinkpad_usb as usb
from thinkpad_usb_gate import Qmp

SECTOR = 512
START = 2048
PART_SECTORS = 262144  # 128 MiB FAT32 partition
PART_BYTES = PART_SECTORS * SECTOR
TOTAL_SECTORS = START + PART_SECTORS + 2048
FAT_OFFSET = START * SECTOR
ESP_GUID = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
SSID = "vora-test"
PASSWORD = "correct-horse-battery"
KEEP = b"Voramnia OVMF test USB: unrelated file must survive.\n"
CANDIDATE_MARK = b"\nVORAMNIA-LAB43-CANDIDATE-12\n"
KEYMAP = {**{chr(c): chr(c) for c in range(ord("a"), ord("z") + 1)},
          **{str(d): str(d) for d in range(10)},
          "-": "minus", ".": "dot", " ": "spc"}


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    with pathlib.Path(path).open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def run(cmd, *, input_bytes=None):
    result = subprocess.run([str(x) for x in cmd], input=input_bytes,
                            capture_output=True, timeout=60)
    if result.returncode:
        raise RuntimeError(f"command failed ({result.returncode}): {cmd}\n"
                           f"{result.stdout.decode(errors='replace')}\n"
                           f"{result.stderr.decode(errors='replace')}")
    return result.stdout


def make_key(folder, name):
    private = folder / (name + ".pem")
    public = folder / (name + ".der")
    run(["openssl", "genpkey", "-algorithm", "ED25519", "-out", private])
    run(["openssl", "pkey", "-in", private, "-pubout", "-outform", "DER",
         "-out", public])
    return private, public, sha256_file(public)


def sign_manifest(manifest, private):
    with tempfile.TemporaryDirectory(prefix="vora-sign-") as tmp:
        path = pathlib.Path(tmp) / "manifest.bin"
        path.write_bytes(manifest)
        return run(["openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                    "-in", path])


def make_bundle(payload, version, private):
    manifest = usb.HEADER.pack(usb.TARGET, version, len(payload),
                               hashlib.sha256(payload).digest())
    return {"payload": payload, "manifest": manifest,
            "sig": sign_manifest(manifest, private), "version": version,
            "sha": sha256_bytes(payload)}


def write_bundle(folder, bundle):
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "BOOTX64.EFI").write_bytes(bundle["payload"])
    (folder / "manifest.bin").write_bytes(bundle["manifest"])
    (folder / "manifest.sig").write_bytes(bundle["sig"])


def verify_bundle(bundle, public_der):
    with tempfile.TemporaryDirectory(prefix="vora-verify-") as tmp:
        folder = pathlib.Path(tmp)
        write_bundle(folder, bundle)
        version, sha, payload, manifest, sig = usb.bundle(folder, public_der)
        if (version, sha, payload, manifest, sig) != (
                bundle["version"], bundle["sha"], bundle["payload"],
                bundle["manifest"], bundle["sig"]):
            raise RuntimeError("fixture bundle did not round-trip through thinkpad_usb")


def guid(text):
    return uuid.UUID(text).bytes_le


def wrap_gpt(part_path, disk_path, label):
    part = part_path.read_bytes()
    if len(part) != PART_BYTES:
        raise RuntimeError("unexpected FAT partition size")
    disk = bytearray(TOTAL_SECTORS * SECTOR)
    mbr = bytearray(SECTOR)
    mbr[446:462] = bytes([0, 0, 2, 0, 0xee, 0xff, 0xff, 0xff]) + struct.pack(
        "<II", 1, TOTAL_SECTORS - 1)
    mbr[510:512] = b"\x55\xaa"
    disk[0:SECTOR] = mbr
    entries = bytearray(128 * 128)
    entries[:16] = guid(ESP_GUID)
    entries[16:32] = guid(str(uuid.uuid5(uuid.NAMESPACE_URL, "vora-ovmf-part-" + label)))
    struct.pack_into("<QQQ", entries, 32, START, START + PART_SECTORS - 1, 0)
    name = "Voramnia Test USB".encode("utf-16le")
    entries[56:56 + len(name)] = name
    ecrc = zlib.crc32(entries)
    backup = TOTAL_SECTORS - 1
    secondary = backup - 32

    def header(current, other, array):
        h = bytearray(SECTOR)
        h[:8] = b"EFI PART"
        struct.pack_into("<IIIIQQQQ", h, 8, 0x10000, 92, 0, 0,
                         current, other, 34, secondary - 1)
        h[56:72] = guid(str(uuid.uuid5(uuid.NAMESPACE_URL, "vora-ovmf-disk-" + label)))
        struct.pack_into("<QIII", h, 72, array, 128, 128, ecrc)
        struct.pack_into("<I", h, 16, zlib.crc32(h[:92]))
        return h

    disk[SECTOR:2 * SECTOR] = header(1, backup, 2)
    disk[2 * SECTOR:2 * SECTOR + len(entries)] = entries
    disk[secondary * SECTOR:secondary * SECTOR + len(entries)] = entries
    disk[backup * SECTOR:(backup + 1) * SECTOR] = header(backup, 1, secondary)
    disk[FAT_OFFSET:FAT_OFFSET + len(part)] = part
    disk_path.write_bytes(disk)


class Mtools:
    def __init__(self, bindir):
        self.bindir = pathlib.Path(bindir)

    def run(self, tool, *args):
        return run([self.bindir / tool, *args])

    def make_disk(self, work, name, root):
        part = work / (name + ".part.img")
        with part.open("wb") as f:
            f.truncate(PART_BYTES)
        self.run("mformat", "-i", part, "-F", "-v", "VORAMNIA",
                 "-h", "64", "-s", "32", "-t", "128", "-c", "1", "::")
        self.run("mcopy", "-s", "-o", "-i", part, root / "EFI", "::/")
        self.run("mcopy", "-s", "-o", "-i", part, root / "VORAMNIA", "::/")
        self.run("mcopy", "-o", "-i", part, root / "KEEP.TXT", "::/")
        disk = work / (name + ".img")
        wrap_gpt(part, disk, name)
        return disk

    def snapshot(self, disk):
        with tempfile.TemporaryDirectory(prefix="vora-usb-snap-") as tmp:
            dest = pathlib.Path(tmp)
            image = f"{disk}@@{FAT_OFFSET}"
            self.run("mcopy", "-s", "-o", "-i", image, "::/EFI", dest)
            self.run("mcopy", "-s", "-o", "-i", image, "::/VORAMNIA", dest)
            self.run("mcopy", "-o", "-i", image, "::/KEEP.TXT", dest)
            result = {}
            for path in sorted(dest.rglob("*")):
                if path.is_file():
                    result[str(path.relative_to(dest))] = sha256_file(path)
            return result


def changed(before, after):
    return {key: [before.get(key), after.get(key)]
            for key in sorted(set(before) | set(after))
            if before.get(key) != after.get(key)}


def convert_png(ppm):
    try:
        from PIL import Image
    except ImportError:
        return None
    png = pathlib.Path(ppm).with_suffix(".png")
    with Image.open(ppm) as image:
        image.save(png)
    return png


def decode_qr(ppm):
    try:
        from PIL import Image
        import zxingcpp
    except ImportError as exc:
        raise RuntimeError("Pillow and zxing-cpp are required for QR decoding") from exc
    with Image.open(ppm) as image:
        code = zxingcpp.read_barcode(image, formats=zxingcpp.BarcodeFormat.QRCode)
        if code:
            return code.text
        width, height = image.size
        crop = image.crop((0, height // 3, width // 2, height))
        crop = crop.resize((crop.width * 2, crop.height * 2))
        code = zxingcpp.read_barcode(crop, formats=zxingcpp.BarcodeFormat.QRCode)
        if code:
            return code.text
    raise RuntimeError(f"no QR code found in {ppm}")


class VM:
    def __init__(self, args, disk, name):
        self.args = args
        self.disk = pathlib.Path(disk)
        self.dir = args.out / "runs" / name
        self.dir.mkdir(parents=True, exist_ok=True)
        self.vars = self.dir / "vars.fd"
        shutil.copyfile(args.vars, self.vars)
        self.serial = self.dir / "serial.log"
        self.serial.write_bytes(b"")
        self.cursor = 0
        self.proc = None
        self.qmp = None
        qemu_data = args.qemu_data
        if qemu_data is None:
            candidate = pathlib.Path(args.qemu).resolve().parent.parent / "share" / "qemu"
            if candidate.is_dir():
                qemu_data = candidate
        self.cmd = [str(args.qemu), "-machine", "q35", "-accel", "tcg",
                    "-cpu", "max", "-m", "512", "-smp", "1",
                    "-display", "none", "-monitor", "none", "-nic", "none",
                    "-no-reboot"]
        if qemu_data:
            self.cmd += ["-L", str(qemu_data)]
        self.cmd += [
            "-drive", f"if=pflash,format=raw,readonly=on,file={args.code.resolve()}",
            "-drive", f"if=pflash,format=raw,file={self.vars.resolve()}",
            "-device", "qemu-xhci,id=usb",
            "-drive", f"if=none,id=stick,format=raw,file={self.disk.resolve()}",
            "-device", "usb-storage,bus=usb.0,drive=stick,removable=true,bootindex=1",
            "-serial", f"file:{self.serial.resolve()}",
            "-qmp", "stdio",
        ]

    def start(self):
        self.err = (self.dir / "qemu.stderr").open("wb")
        self.proc = subprocess.Popen(self.cmd, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=self.err)
        self.qmp = Qmp(self.proc)
        return self

    def data(self):
        return self.serial.read_bytes() if self.serial.exists() else b""

    def text(self):
        return self.data().decode(errors="replace")

    def wait(self, marker, timeout=30):
        if isinstance(marker, str):
            marker = marker.encode()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            data = self.data()
            index = data.find(marker, self.cursor)
            if index >= 0:
                end = index + len(marker)
                chunk = data[self.cursor:end]
                self.cursor = end
                return chunk
            if self.proc.poll() is not None:
                raise RuntimeError(f"QEMU exited before marker {marker!r}\n"
                                   f"serial tail:\n{data[-3000:].decode(errors='replace')}")
            time.sleep(0.05)
        raise RuntimeError(f"timeout waiting for {marker!r}\n"
                           f"serial tail:\n{self.data()[-3000:].decode(errors='replace')}")

    def expect_absent(self, marker):
        if isinstance(marker, str):
            marker = marker.encode()
        if marker in self.data():
            raise RuntimeError(f"unexpected serial marker {marker!r}")

    def key(self, qcode, delay=0.09):
        self.qmp.key(qcode)
        time.sleep(delay)

    def type_text(self, text):
        for ch in text:
            if ch not in KEYMAP:
                raise RuntimeError(f"no QMP key mapping for {ch!r}")
            self.key(KEYMAP[ch], 0.11)

    def screenshot(self, name):
        path = self.dir / (name + ".ppm")
        self.qmp.call("screendump", filename=str(path))
        time.sleep(0.12)
        return path

    def wait_screen_change(self, previous, name, timeout=5):
        previous_hash = sha256_file(previous)
        deadline = time.monotonic() + timeout
        last_hash = None
        while time.monotonic() < deadline:
            path = self.screenshot(name)
            current_hash = sha256_file(path)
            if current_hash != previous_hash:
                if current_hash == last_hash:
                    return path
                last_hash = current_hash
            time.sleep(0.12)
        raise RuntimeError(f"screen did not change to {name}; see {self.dir}")

    def stop(self):
        self.qmp.call("stop")
        time.sleep(0.1)

    def cont(self):
        self.qmp.call("cont")
        time.sleep(0.1)

    def check_no_fatal(self):
        if b"FATAL EXCEPTION" in self.data():
            raise RuntimeError(f"guest reported FATAL EXCEPTION; see {self.dir}")

    def close(self):
        if self.proc is None:
            return
        if self.proc.poll() is None:
            try:
                self.qmp.call("quit")
            except Exception:
                pass
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.terminate()
                try:
                    self.proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait()
        try:
            self.err.close()
        except Exception:
            pass
        self.proc = None


class Gate:
    def __init__(self, args):
        self.args = args
        self.out = args.out
        self.out.mkdir(parents=True, exist_ok=False)
        self.work = self.out / "work"
        self.work.mkdir()
        self.mtools = Mtools(args.mtools)
        self.receipt = {"status": "RUNNING", "inputs": {}, "scenarios": {}}
        self.failures = []
        self.inputs = {
            "qemu": args.qemu, "ovmf_code": args.code, "ovmf_vars": args.vars,
            "firmware": args.firmware, "lab43": args.lab43,
            "lab42": args.lab42, "trial10": args.trial10,
        }
        for name, path in self.inputs.items():
            self.receipt["inputs"][name] = {
                "path": str(path.resolve()), "sha256": sha256_file(path),
                "bytes": path.stat().st_size,
            }
        self.keys = {}
        for name in ("factory", "owner", "other"):
            self.keys[name] = make_key(self.work, name)
        self.factory_private, self.factory_public, self.factory_fp = self.keys["factory"]
        self.owner_private, self.owner_public, self.owner_fp = self.keys["owner"]
        self.other_private, self.other_public, self.other_fp = self.keys["other"]
        self.factory_der = self.factory_public.read_bytes()
        self.owner_der = self.owner_public.read_bytes()
        self.trial10_payload = args.trial10.read_bytes()
        self.lab43_payload = args.lab43.read_bytes()
        self.lab42_payload = args.lab42.read_bytes()
        self.candidate_payload = self.lab43_payload + CANDIDATE_MARK
        self.factory_bundle = make_bundle(self.trial10_payload, 10, self.factory_private)
        self.lab43_bundle = make_bundle(self.lab43_payload, 11, self.owner_private)
        self.candidate_bundle = make_bundle(self.candidate_payload, 12, self.owner_private)
        self.lab42_bundle = make_bundle(self.lab42_payload, 12, self.owner_private)
        self.other_candidate_sig = sign_manifest(self.candidate_bundle["manifest"],
                                                 self.other_private)
        verify_bundle(self.factory_bundle, self.factory_der)
        verify_bundle(self.lab43_bundle, self.owner_der)
        verify_bundle(self.candidate_bundle, self.owner_der)
        verify_bundle(self.lab42_bundle, self.owner_der)
        self.receipt["fixture"] = {
            "trial10_sha256": self.factory_bundle["sha"],
            "lab43_sha256": self.lab43_bundle["sha"],
            "candidate_sha256": self.candidate_bundle["sha"],
            "lab42_sha256": self.lab42_bundle["sha"],
            "factory_key_sha256": self.factory_fp,
            "owner_key_sha256": self.owner_fp,
            "other_key_sha256": self.other_fp,
        }

    def build_usb(self, name, active, incoming=None, staged=None, firmware=True, update_url=None,
                  firmware_data=None):
        root = self.work / (name + "-root")
        if root.exists():
            shutil.rmtree(root)
        (root / "EFI" / "BOOT").mkdir(parents=True)
        (root / "VORAMNIA" / "VERSIONS").mkdir(parents=True)
        (root / "EFI" / "BOOT" / "BOOTX64.EFI").write_bytes(active["payload"])
        (root / "VORAMNIA" / "KEY.DER").write_bytes(self.factory_der)
        (root / "VORAMNIA" / "OWNER.DER").write_bytes(self.owner_der)
        marker = b"VORAMNIA-USB-1\n" + self.factory_bundle["sha"].encode() + b"\n"
        if len(marker) != 80:
            raise RuntimeError("FACTORY.TXT must be 80 bytes")
        (root / "VORAMNIA" / "FACTORY.TXT").write_bytes(marker)
        write_bundle(root / "VORAMNIA" / "VERSIONS" / self.factory_bundle["sha"],
                     self.factory_bundle)
        write_bundle(root / "VORAMNIA" / "VERSIONS" / active["sha"], active)
        if staged is not None:
            write_bundle(root / "VORAMNIA" / "VERSIONS" / staged["sha"], staged)
        if incoming is not None:
            folder = root / "VORAMNIA" / "INCOMING"
            folder.mkdir()
            for filename, data in incoming.items():
                (folder / filename).write_bytes(data)
        if firmware_data is not None:
            (root / "VORAMNIA" / "FW8265.BIN").write_bytes(firmware_data)
        elif firmware:
            shutil.copyfile(self.args.firmware, root / "VORAMNIA" / "FW8265.BIN")
        if update_url is not None:
            if isinstance(update_url, str):
                update_url = update_url.encode("ascii")
            (root / "VORAMNIA" / "UPDATE.URL").write_bytes(update_url)
        (root / "KEEP.TXT").write_bytes(KEEP)
        disk = self.mtools.make_disk(self.work, name, root)
        return disk

    def record(self, name, data, ok=True):
        self.receipt["scenarios"][name] = data
        print(f"{'PASS' if ok else 'FAIL'}: {name}")
        for line in data.get("summary", []):
            print("  " + line)

    def report_line(self, vm, prefix):
        for line in vm.text().splitlines():
            if prefix in line:
                return line.strip()
        raise RuntimeError(f"missing report line {prefix!r}")

    def screenshot_png(self, path):
        png = convert_png(path)
        return str(png) if png else None

    def scenario_lab43_w_no_card(self, name="lab43_w_no_card",
                                 update_url="http://192.0.2.50:8080/voramnia/\n"):
        disk = self.build_usb(name, self.lab43_bundle, update_url=update_url)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.wait("W: Wi-Fi fetch signed update (stage on USB, then apply)")
            vm.wait("ENTER: boot  D: input diagnostics  ESC: exit to firmware")
            time.sleep(0.5)
            vm.expect_absent("ACTIVE BOOT FILE CHANGED")
            if self.mtools.snapshot(disk) != before:
                raise RuntimeError("USB changed while waiting at the boot menu")
            menu = vm.screenshot("lab43_boot_menu")
            vm.key("w")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 0")
            vm.wait("NO INCOMING PACKAGE")
            vm.wait("F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)")
            initial = vm.screenshot("lab43_w_initial")
            vm.key("f")
            cred_empty = vm.wait_screen_change(initial, "lab43_credential_empty")
            vm.type_text(SSID)
            cred_ssid = vm.wait_screen_change(cred_empty, "lab43_credential_ssid_masked")
            vm.key("ret")
            cred_pass_empty = vm.wait_screen_change(cred_ssid, "lab43_credential_pass_empty")
            vm.type_text(PASSWORD)
            cred_pass = vm.wait_screen_change(cred_pass_empty, "lab43_credential_pass_masked")
            vm.key("ret")
            action = vm.wait_screen_change(cred_pass, "lab43_fetch_action_prompt")
            vm.key("f")
            vm.wait("VORA-INIT6 T=43 P=01", timeout=30)
            vm.wait("NO UPDATE ACTION")
            vm.wait("Nothing changed the active boot file or factory copy.")
            time.sleep(0.3)
            report_shot = vm.screenshot("lab43_no_card_report")
            report = self.report_line(vm, "VORA-INIT6 T=43")
            qr = None
            qr_error = None
            try:
                qr = decode_qr(report_shot)
                if qr != report:
                    raise RuntimeError(f"QR mismatch: {qr!r} != {report!r}")
            except RuntimeError as exc:
                qr_error = str(exc)
                self.failures.append(f"{name}: {qr_error}")
            text = vm.text()
            if SSID in text or PASSWORD in text:
                raise RuntimeError("credential text appeared in serial log")
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError(f"USB changed on no-card fetch: {changed(before, after)}")
            vm.check_no_fatal()
            probe = ("compiled fallback (no UPDATE.URL)" if update_url is None
                     else "UPDATE.URL override")
            summary = [f"report={report}",
                       f"qr={qr}" if qr is not None else f"qr_error={qr_error}",
                       f"probe={probe}",
                       "credential prompt screenshots captured; serial has no credential text",
                       "USB snapshot unchanged"]
            self.record(name, {
                "summary": summary,
                "report": report, "qr": qr, "qr_error": qr_error,
                "screenshots": [self.screenshot_png(p) for p in
                                (menu, initial, cred_empty, cred_ssid, cred_pass, action, report_shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            }, ok=qr_error is None)
        finally:
            vm.close()

    def scenario_lab43_url_refusal(self, kind, update_url, expected_detail, expected_j):
        name = f"lab43_url_{kind}_refused"
        disk = self.build_usb(name, self.lab43_bundle, update_url=update_url)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.wait("W: Wi-Fi fetch signed update (stage on USB, then apply)")
            time.sleep(0.4)
            vm.expect_absent("ACTIVE BOOT FILE CHANGED")
            if self.mtools.snapshot(disk) != before:
                raise RuntimeError("USB changed while waiting at the boot menu")
            vm.key("w")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 0")
            vm.wait("F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)")
            vm.key("f")
            vm.wait("VORA-INIT6 T=43")
            vm.wait(expected_detail)
            vm.wait("Nothing changed the active boot file or factory copy.")
            time.sleep(0.3)
            shot = vm.screenshot(name)
            report = self.report_line(vm, "VORA-INIT6 T=43")
            if not report.endswith(" " + expected_j):
                raise RuntimeError(f"unexpected report J fields: {report!r}")
            qr = decode_qr(shot)
            if qr != report:
                raise RuntimeError(f"QR mismatch: {qr!r} != {report!r}")
            if SSID in vm.text() or PASSWORD in vm.text():
                raise RuntimeError("URL refusal asked for credentials")
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError(f"USB changed on URL refusal {kind}: {changed(before, after)}")
            vm.check_no_fatal()
            self.record(name, {
                "summary": [f"report={report}",
                            f"detail={expected_detail}",
                            "manual F refused before card access; USB snapshot unchanged"],
                "report": report, "qr": qr,
                "screenshots": [self.screenshot_png(shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            })
        finally:
            vm.close()

    def scenario_lab43_refusal(self, kind, incoming, expected_status):
        name = f"lab43_refusal_{kind}"
        disk = self.build_usb(name, self.lab43_bundle, incoming=incoming)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("w")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 0")
            vm.wait(expected_status)
            vm.wait("F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)")
            shot = vm.screenshot(name)
            vm.key("a")
            vm.wait("No verified staged package. Press F first.")
            time.sleep(0.2)
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError(f"USB changed on refusal {kind}: {changed(before, after)}")
            vm.check_no_fatal()
            self.record(name, {
                "summary": [f"status={expected_status}",
                            "A refused: No verified staged package. Press F first.",
                            "USB snapshot unchanged"],
                "status": expected_status,
                "screenshots": [self.screenshot_png(shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            })
        finally:
            vm.close()

    def scenario_lab43_w_apply_restore(self):
        name = "lab43_w_apply_restore"
        disk = self.build_usb(name, self.lab43_bundle,
                              incoming={"BOOTX64.EFI": self.candidate_bundle["payload"],
                                        "manifest.bin": self.candidate_bundle["manifest"],
                                        "manifest.sig": self.candidate_bundle["sig"]},
                              staged=self.candidate_bundle)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name + "_apply").start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("w")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 12")
            vm.wait("INCOMING PACKAGE VERIFIED - PRESS S TO STAGE")
            vm.key("a")
            vm.wait("Confirm apply. Press Y; any other key cancels.")
            vm.key("n")
            vm.wait("Apply canceled. Nothing changed.")
            vm.stop()
            after_cancel = self.mtools.snapshot(disk)
            if after_cancel != before:
                raise RuntimeError("USB changed after apply cancel")
            vm.cont()
            vm.key("a")
            vm.wait("Confirm apply. Press Y; any other key cancels.")
            vm.key("y")
            vm.wait("SIGNED UPDATE APPLIED; POWER OFF TO BOOT IT")
            vm.wait("ACTIVE BOOT FILE CHANGED. POWER OFF TO BOOT IT.")
            time.sleep(0.2)
            vm.stop()
            after_apply = self.mtools.snapshot(disk)
            apply_changed = changed(before, after_apply)
            if set(apply_changed) != {"EFI/BOOT/BOOTX64.EFI"}:
                raise RuntimeError(f"apply changed unexpected paths: {apply_changed}")
            if after_apply["EFI/BOOT/BOOTX64.EFI"] != self.candidate_bundle["sha"]:
                raise RuntimeError("active boot file is not the candidate")
            vm.check_no_fatal()
        finally:
            vm.close()
        vm = VM(self.args, disk, name + "_candidate").start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("w")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 12  FACTORY 10  CANDIDATE 12")
            vm.wait("PACKAGE NOT NEWER THAN ACTIVE BUILD - REFUSED")
            vm.key("r")
            vm.wait("Confirm factory Trial 10 restore. Press Y; any other key cancels.")
            vm.key("n")
            vm.wait("Restore canceled. Nothing changed.")
            vm.stop()
            after_restore_cancel = self.mtools.snapshot(disk)
            if after_restore_cancel != after_apply:
                raise RuntimeError("USB changed after restore cancel")
            vm.cont()
            vm.key("r")
            vm.wait("Confirm factory Trial 10 restore. Press Y; any other key cancels.")
            vm.key("y")
            vm.wait("FACTORY TRIAL 10 RECOVERY RESTORED")
            vm.wait("ACTIVE BOOT FILE CHANGED. POWER OFF TO BOOT IT.")
            time.sleep(0.2)
            vm.stop()
            after_rollback = self.mtools.snapshot(disk)
            rollback_changed = changed(after_apply, after_rollback)
            if set(rollback_changed) != {"EFI/BOOT/BOOTX64.EFI"}:
                raise RuntimeError(f"rollback changed unexpected paths: {rollback_changed}")
            if after_rollback["EFI/BOOT/BOOTX64.EFI"] != self.factory_bundle["sha"]:
                raise RuntimeError("active boot file is not factory Trial 10")
            vm.check_no_fatal()
        finally:
            vm.close()
        vm = VM(self.args, disk, name + "_restored").start()
        try:
            vm.wait("Voramnia USB Trial 10 - no disk writes")
            vm.wait("ENTER: boot  D: input diagnostics  ESC: exit to firmware")
            shot = vm.screenshot("lab43_restored_trial10")
            vm.stop()
            after_boot = self.mtools.snapshot(disk)
            if after_boot != after_rollback:
                raise RuntimeError("USB changed while booting restored Trial 10")
            vm.check_no_fatal()
            self.record(name, {
                "summary": [
                    "apply cancel unchanged; A+Y changed only EFI/BOOT/BOOTX64.EFI",
                    "candidate boot reported ACTIVE 12 FACTORY 10",
                    "restore cancel unchanged; R+Y changed only EFI/BOOT/BOOTX64.EFI",
                    "restored image booted Voramnia USB Trial 10",
                ],
                "disk_before": before,
                "disk_after_cancel": after_cancel,
                "disk_after_apply": after_apply,
                "disk_after_restore_cancel": after_restore_cancel,
                "disk_after_rollback": after_rollback,
                "disk_after_trial10_boot": after_boot,
                "apply_changed": apply_changed,
                "rollback_changed": rollback_changed,
                "screenshots": [self.screenshot_png(shot)],
            })
        finally:
            vm.close()

    def scenario_lab43_u_stage_apply_restore(self):
        name = "lab43_u_stage_apply_restore"
        disk = self.build_usb(name, self.lab43_bundle,
                              incoming={"BOOTX64.EFI": self.candidate_bundle["payload"],
                                        "manifest.bin": self.candidate_bundle["manifest"],
                                        "manifest.sig": self.candidate_bundle["sig"]})
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("u")
            vm.wait("VORAMNIA SIGNED USB UPDATE 1")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 12")
            vm.wait("INCOMING PACKAGE VERIFIED - PRESS S TO STAGE")
            vm.key("s")
            vm.wait("SIGNED PACKAGE STAGED; ACTIVE AND FACTORY UNCHANGED")
            vm.wait("Press A, then Y, to apply this signed package.")
            vm.stop()
            after_stage = self.mtools.snapshot(disk)
            stage_changed = changed(before, after_stage)
            expected_stage = {
                f"VORAMNIA/VERSIONS/{self.candidate_bundle['sha']}/BOOTX64.EFI",
                f"VORAMNIA/VERSIONS/{self.candidate_bundle['sha']}/manifest.bin",
                f"VORAMNIA/VERSIONS/{self.candidate_bundle['sha']}/manifest.sig",
            }
            if set(stage_changed) != expected_stage:
                raise RuntimeError(f"stage changed unexpected paths: {stage_changed}")
            vm.cont()
            vm.key("a")
            vm.wait("Confirm apply. Press Y; any other key cancels.")
            vm.key("y")
            vm.wait("SIGNED UPDATE APPLIED; POWER OFF TO BOOT IT")
            vm.stop()
            after_apply = self.mtools.snapshot(disk)
            apply_changed = changed(after_stage, after_apply)
            if set(apply_changed) != {"EFI/BOOT/BOOTX64.EFI"}:
                raise RuntimeError(f"U apply changed unexpected paths: {apply_changed}")
            if after_apply["EFI/BOOT/BOOTX64.EFI"] != self.candidate_bundle["sha"]:
                raise RuntimeError("U apply did not install candidate")
            vm.cont()
            vm.key("r")
            vm.wait("Confirm factory Trial 10 restore. Press Y; any other key cancels.")
            vm.key("y")
            vm.wait("FACTORY TRIAL 10 RECOVERY RESTORED")
            vm.stop()
            after_rollback = self.mtools.snapshot(disk)
            rollback_changed = changed(after_apply, after_rollback)
            if set(rollback_changed) != {"EFI/BOOT/BOOTX64.EFI"}:
                raise RuntimeError(f"U rollback changed unexpected paths: {rollback_changed}")
            if after_rollback["EFI/BOOT/BOOTX64.EFI"] != self.factory_bundle["sha"]:
                raise RuntimeError("U rollback did not restore factory Trial 10")
            vm.cont()
            vm.key("esc")
            vm.wait("Update screen closed. Press ENTER to boot the current build, or power off to boot an applied update.")
            vm.stop()
            after_close = self.mtools.snapshot(disk)
            if after_close != after_rollback:
                raise RuntimeError("USB changed after closing U screen")
            vm.check_no_fatal()
            self.record(name, {
                "summary": [
                    "U screen S wrote only the three candidate VERSIONS files",
                    "A+Y changed only EFI/BOOT/BOOTX64.EFI",
                    "R+Y changed only EFI/BOOT/BOOTX64.EFI and restored factory Trial 10",
                ],
                "disk_before": before,
                "disk_after_stage": after_stage,
                "disk_after_apply": after_apply,
                "disk_after_rollback": after_rollback,
                "disk_after_close": after_close,
                "stage_changed": stage_changed,
                "apply_changed": apply_changed,
                "rollback_changed": rollback_changed,
            })
        finally:
            vm.close()

    def scenario_lab43_missing_firmware(self):
        name = "lab43_missing_firmware"
        disk = self.build_usb(name, self.lab43_bundle, firmware=False)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("w")
            vm.wait("8265 firmware missing or hash failed on this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 0")
            vm.wait("NO INCOMING PACKAGE")
            vm.wait("F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)")
            vm.key("f")
            vm.wait("8265 FIRMWARE MISSING OR HASH FAILED ON THIS USB. NOTHING FETCHED.")
            shot = vm.screenshot(name)
            vm.key("a")
            vm.wait("No verified staged package. Press F first.")
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError("USB changed on missing firmware refusal")
            vm.check_no_fatal()
            self.record(name, {
                "summary": ["F refused before credentials because FW8265.BIN is missing",
                            "A refused; USB snapshot unchanged"],
                "screenshots": [self.screenshot_png(shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            })
        finally:
            vm.close()

    def scenario_lab43_wrong_firmware_size(self):
        name = "lab43_wrong_firmware_size"
        disk = self.build_usb(name, self.lab43_bundle, firmware_data=b"\0" * 1024)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Voramnia WIFI LAB 43 - manual signed update")
            vm.key("w")
            vm.wait("8265 firmware missing or hash failed on this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("ACTIVE 11  FACTORY 10  CANDIDATE 0")
            vm.wait("NO INCOMING PACKAGE")
            vm.wait("F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)")
            vm.key("f")
            vm.wait("8265 FIRMWARE MISSING OR HASH FAILED ON THIS USB. NOTHING FETCHED.")
            shot = vm.screenshot(name)
            vm.key("a")
            vm.wait("No verified staged package. Press F first.")
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError("USB changed on wrong firmware size refusal")
            vm.check_no_fatal()
            self.record(name, {
                "summary": ["truncated FW8265.BIN refused before credentials",
                            "F refused; A refused; USB snapshot unchanged"],
                "screenshots": [self.screenshot_png(shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            })
        finally:
            vm.close()

    def scenario_lab42_no_card(self, name="lab42_no_card", update_url=None):
        disk = self.build_usb(name, self.lab42_bundle, update_url=update_url)
        before = self.mtools.snapshot(disk)
        vm = VM(self.args, disk, name).start()
        try:
            vm.wait("Native 8265 test selected. Power off for the normal desktop.")
            vm.expect_absent("W: Wi-Fi fetch signed update")
            vm.wait("8265 firmware verified from this USB.")
            vm.wait("Signed update state snapshotted for native fetch.")
            vm.wait("VORAMNIA: EXIT_BOOT_SERVICES OK")
            vm.wait("VORAMNIA: NATIVE INTEL FIRMWARE INIT AFTER EXIT BOOT SERVICES")
            time.sleep(0.5)
            cred_empty = vm.screenshot("lab42_credential_empty")
            vm.type_text(SSID)
            cred_ssid = vm.wait_screen_change(cred_empty, "lab42_credential_ssid_masked")
            vm.key("ret")
            cred_pass_empty = vm.wait_screen_change(cred_ssid, "lab42_credential_pass_empty")
            vm.type_text(PASSWORD)
            cred_pass = vm.wait_screen_change(cred_pass_empty, "lab42_credential_pass_masked")
            vm.key("ret")
            vm.wait("VORAMNIA: LOCAL CREDENTIALS ENTERED - PRIVATE RAM ONLY", timeout=15)
            time.sleep(0.3)
            action = vm.screenshot("lab42_fetch_action_prompt")
            vm.key("f")
            vm.wait("VORAMNIA: MANUAL NETWORK UPDATE REQUESTED")
            vm.wait("VORA-INIT6 T=42 P=01", timeout=30)
            vm.wait("VORAMNIA: RAM STAGE / NO USB WRITE / NO AUTO-UPLOAD")
            time.sleep(0.3)
            report_shot = vm.screenshot("lab42_no_card_report")
            report = self.report_line(vm, "VORA-INIT6 T=42")
            qr = None
            qr_error = None
            try:
                qr = decode_qr(report_shot)
                if qr != report:
                    raise RuntimeError(f"Lab 42 QR mismatch: {qr!r} != {report!r}")
            except RuntimeError as exc:
                qr_error = str(exc)
                self.failures.append(f"{name}: {qr_error}")
            text = vm.text()
            if SSID in text or PASSWORD in text:
                raise RuntimeError("Lab 42 credential text appeared in serial log")
            vm.stop()
            after = self.mtools.snapshot(disk)
            if after != before:
                raise RuntimeError(f"Lab 42 USB changed: {changed(before, after)}")
            vm.check_no_fatal()
            summary = [f"report={report}",
                       f"qr={qr}" if qr is not None else f"qr_error={qr_error}",
                       "no boot-menu W in Lab 42 image; native PS/2 prompt and F action ran",
                       "USB snapshot unchanged"]
            self.record(name, {
                "summary": summary,
                "report": report, "qr": qr, "qr_error": qr_error,
                "screenshots": [self.screenshot_png(p) for p in
                                (cred_empty, cred_ssid, cred_pass, action, report_shot)],
                "disk_before": before, "disk_after": after,
                "changed": changed(before, after),
            }, ok=qr_error is None)
        finally:
            vm.close()

    def run(self, selected):
        scenarios = {
            "lab43_w_no_card": self.scenario_lab43_w_no_card,
            "lab43_url_fallback_no_card": lambda: self.scenario_lab43_w_no_card(
                "lab43_url_fallback_no_card", None),
            "lab43_refusal_missing": lambda: self.scenario_lab43_refusal(
                "missing", None, "NO INCOMING PACKAGE"),
            "lab43_refusal_unsigned": lambda: self.scenario_lab43_refusal(
                "unsigned",
                {"BOOTX64.EFI": self.candidate_bundle["payload"],
                 "manifest.bin": self.candidate_bundle["manifest"]},
                "UNSIGNED PACKAGE - REFUSED"),
            "lab43_refusal_bad_signature": lambda: self.scenario_lab43_refusal(
                "bad_signature",
                {"BOOTX64.EFI": self.candidate_bundle["payload"],
                 "manifest.bin": self.candidate_bundle["manifest"],
                 "manifest.sig": self.other_candidate_sig},
                "BAD SIGNATURE - REFUSED"),
            "lab43_refusal_zero_signature": lambda: self.scenario_lab43_refusal(
                "zero_signature",
                {"BOOTX64.EFI": self.candidate_bundle["payload"],
                 "manifest.bin": self.candidate_bundle["manifest"],
                 "manifest.sig": bytes(64)},
                "BAD SIGNATURE - REFUSED"),
            "lab43_refusal_bad_hash": lambda: self.scenario_lab43_refusal(
                "bad_hash",
                {"BOOTX64.EFI": self.candidate_bundle["payload"][:-1] + bytes([self.candidate_bundle["payload"][-1] ^ 1]),
                 "manifest.bin": self.candidate_bundle["manifest"],
                 "manifest.sig": self.candidate_bundle["sig"]},
                "WRONG PACKAGE HASH - REFUSED"),
            "lab43_url_https_refused": lambda: self.scenario_lab43_url_refusal(
                "https", "https://192.0.2.50:8443/voramnia/\n",
                "HTTPS NOT AVAILABLE - REFUSED", "J=0000050100"),
            "lab43_url_malformed_refused": lambda: self.scenario_lab43_url_refusal(
                "malformed", "ftp://192.0.2.50/voramnia/\n",
                "UPDATE URL INVALID - REFUSED", "J=0000040100"),
            "lab43_url_oversized_refused": lambda: self.scenario_lab43_url_refusal(
                "oversized", b"http://" + b"a" * 300 + b"\n",
                "UPDATE URL INVALID - REFUSED", "J=0000040100"),
            "lab43_w_apply_restore": self.scenario_lab43_w_apply_restore,
            "lab43_u_stage_apply_restore": self.scenario_lab43_u_stage_apply_restore,
            "lab43_missing_firmware": self.scenario_lab43_missing_firmware,
            "lab43_wrong_firmware_size": self.scenario_lab43_wrong_firmware_size,
            "lab42_no_card": self.scenario_lab42_no_card,
        }
        for name in selected:
            if name not in scenarios:
                raise RuntimeError(f"unknown scenario {name}")
            scenarios[name]()
        self.receipt["status"] = "FAIL" if self.failures else "PASS"
        self.receipt["failures"] = self.failures
        (self.out / "receipt.json").write_text(json.dumps(self.receipt, indent=2) + "\n")
        print(f"{self.receipt['status']}: OVMF gate completed; receipt: {self.out / 'receipt.json'}")
        if self.failures:
            for failure in self.failures:
                print("  FAILURE: " + failure)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", required=True, type=pathlib.Path)
    parser.add_argument("--qemu-data", type=pathlib.Path)
    parser.add_argument("--code", required=True, type=pathlib.Path)
    parser.add_argument("--vars", required=True, type=pathlib.Path)
    parser.add_argument("--mtools", required=True, type=pathlib.Path,
                        help="directory containing mformat, mcopy, mtype")
    parser.add_argument("--firmware", required=True, type=pathlib.Path)
    parser.add_argument("--lab43", required=True, type=pathlib.Path)
    parser.add_argument("--lab42", required=True, type=pathlib.Path)
    parser.add_argument("--trial10", required=True, type=pathlib.Path)
    parser.add_argument("--out", required=True, type=pathlib.Path)
    parser.add_argument("--pydeps", type=pathlib.Path)
    parser.add_argument("--scenarios", default="",
                        help="comma-separated subset; default runs all")
    args = parser.parse_args()
    if args.pydeps:
        sys.path.insert(0, str(args.pydeps.resolve()))
    selected = [s for s in args.scenarios.split(",") if s] or [
        "lab43_w_no_card",
        "lab43_url_fallback_no_card",
        "lab43_refusal_missing",
        "lab43_refusal_unsigned",
        "lab43_refusal_bad_signature",
        "lab43_refusal_zero_signature",
        "lab43_refusal_bad_hash",
        "lab43_url_https_refused",
        "lab43_url_malformed_refused",
        "lab43_url_oversized_refused",
        "lab43_w_apply_restore",
        "lab43_u_stage_apply_restore",
        "lab43_missing_firmware",
        "lab43_wrong_firmware_size",
        "lab42_no_card",
    ]
    Gate(args).run(selected)


if __name__ == "__main__":
    main()
