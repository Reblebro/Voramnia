#!/usr/bin/env python3
"""Verify a VM-booted Voramnia report upload and read-only update query."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import time
from thinkpad_usb_gate import Qmp


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def boot(qemu, image, code, vars_image, out, flavor, signed=None):
    out.mkdir()
    vars = out / "vars.fd"
    serial = out / "serial.log"
    shutil.copyfile(vars_image, vars)
    cmd = [qemu, "-machine", "q35,i8042=off", "-accel", "tcg", "-cpu",
           "max,hypervisor=off" if flavor == "guard" else "max", "-m", "512", "-smp", "1",
           "-display", "none", "-monitor", "none", "-no-reboot",
           "-drive", f"if=pflash,format=raw,readonly=on,file={code}",
           "-drive", f"if=pflash,format=raw,file={vars}",
           "-device", "qemu-xhci,id=usb", "-device", "usb-kbd,bus=usb.0",
           "-drive", f"if=none,id=trial,format=raw,readonly=on,file={image}",
           "-device", "usb-storage,bus=usb.0,drive=trial,removable=true,bootindex=1",
           "-serial", f"file:{serial}"]
    if flavor in ("offline","signed-offline"):
        cmd += ["-nic", "none"]
    else:
        peer = Path(__file__).resolve().with_name("uefi_relay_peer.py")
        argv = [sys.executable, str(peer), str(out), flavor]
        if signed:
            argv.append(str(signed))
        fixture = shlex.join(argv).replace(",", ",,")
        cmd += ["-netdev", "user,id=relay,restrict=on,guestfwd=tcp:10.0.2.100:18080-cmd:" + fixture,
                "-device", "virtio-net-pci,netdev=relay,romfile="]
    wants_download = flavor in ("manual", "damaged", "signed-manual", "signed-damaged")
    if wants_download:
        cmd += ["-qmp", "stdio"]
    (out / "command.json").write_text(json.dumps(cmd, indent=2) + "\n")
    observed = b""
    with (out / "qemu.stderr").open("wb") as err:
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE if wants_download else subprocess.DEVNULL,
                                stdout=subprocess.PIPE if wants_download else subprocess.DEVNULL, stderr=err)
        try:
            qmp = Qmp(proc) if wants_download else None
            pressed = False
            deadline = time.monotonic() + 75
            while proc.poll() is None and time.monotonic() < deadline:
                observed = serial.read_bytes() if serial.exists() else b""
                if qmp and not pressed and b"VORA RELAY LAB: PRESS U TO " in observed:
                    qmp.key("u")
                    pressed = True
                if b"INPUT LOOP HEARTBEAT" in observed or b"FATAL EXCEPTION" in observed:
                    break
                time.sleep(.15)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(2)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            vars.unlink()
    if (b"INPUT LOOP HEARTBEAT" not in observed or b"FATAL EXCEPTION" in observed
            or b"STATE DISK READY" in observed or b"EXIT_BOOT_SERVICES OK" not in observed):
        raise RuntimeError(f"{flavor}: normal desktop boot not reached; see {out}")
    if signed:
        authenticated = b"SIGNATURE AND UPGRADE VERSION VERIFIED" in observed
        candidate = b"SIGNED HANDOFF CANDIDATE ACTIVE" in observed
        boot_once = b"STARTING VERIFIED CANDIDATE FOR ONE BOOT" in observed
        offer_seen = (out / "offer.read").is_file()
        fetched = (out / "image.read").is_file()
        refused = b"SIGNED OFFER REJECTED" in observed
        wrong_hash = b"SIGNED IMAGE DIGEST REJECTED" in observed
        report = (out / "report.json").is_file()
        actual = (authenticated,candidate,boot_once,offer_seen,fetched,refused,wrong_hash,report)
        expected = {
            "signed-unapproved": (True,False,False,True,False,False,False,True),
            "signed-manual": (True,True,True,True,True,False,False,True),
            "signed-damaged": (True,False,False,True,True,False,True,True),
            "signed-bad-signature": (False,False,False,True,False,True,False,True),
            "signed-rollback": (False,False,False,True,False,True,False,True),
            "signed-offline": (False,False,False,False,False,False,False,False),
        }[flavor]
        if expected != actual:
            raise RuntimeError(f"{flavor}: unexpected signed results {actual}; see {out}")
        return dict(case=flavor, report_received=report, authentic_offer=authenticated,
                    file_requested=fetched, native_candidate_started=candidate,
                    bad_image_rejected=wrong_hash, bad_offer_rejected=refused, desktop_booted=True)
    ack = b"DEVICE REPORT ACKNOWLEDGED" in observed
    offer = b"UPDATE METADATA READ; NOTHING INSTALLED" in observed
    report = (out / "report.json").is_file()
    latest = (out / "latest.read").is_file()
    fetched = (out / "download.read").is_file()
    verified = b"TEST DOWNLOAD VERIFIED IN MEMORY" in observed
    rejected = b"DOWNLOAD DIGEST REJECTED" in observed
    expected = {
        "connected": (True, True, True, True, False, False, False),
        "manual": (True, True, True, True, True, True, False),
        "damaged": (True, True, True, True, True, False, True),
        "bad-ack": (False, False, True, False, False, False, False),
        "offline": (False, False, False, False, False, False, False),
        "guard": (False, False, False, False, False, False, False),
    }[flavor]
    if (ack, offer, report, latest, fetched, verified, rejected) != expected:
        raise RuntimeError(f"{flavor}: unexpected relay results; see {out}")
    if flavor == "guard" and b"NOT A TCG TEST GUEST; NETWORK SKIPPED" not in observed:
        raise RuntimeError("Missing virtual-only relay guard")
    return dict(case=flavor, report_received=report, report_acknowledged=ack,
                update_metadata_read=offer, test_file_fetched=fetched,
                test_digest_verified=verified, test_digest_rejected=rejected, desktop_booted=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--qemu", required=True)
    for opt in ("image", "code", "vars", "out"):
        p.add_argument("--" + opt, type=Path, required=True)
    p.add_argument("--signed-fixtures", type=Path)
    args = p.parse_args()
    out = args.out.resolve()
    out.mkdir()
    checksum = sha(args.image)
    signed = args.signed_fixtures.resolve() if args.signed_fixtures else None
    flavors = ("signed-unapproved","signed-manual","signed-damaged","signed-bad-signature",
               "signed-rollback","signed-offline") if signed else (
               "connected", "offline", "bad-ack", "manual", "damaged", "guard")
    with ThreadPoolExecutor(max_workers=3) as pool:
        runs = [pool.submit(boot, args.qemu, args.image.resolve(), args.code.resolve(), args.vars.resolve(),
                            out / variant, variant, signed) for variant in flavors]
        evidence = [r.result() for r in runs]
    if sha(args.image) != checksum:
        raise RuntimeError("Read-only boot image changed")
    (out / "receipt.json").write_text(json.dumps({
        "status": "PASS", "physical_thinkpad": False, "firmware_only_transport": True,
        "persistent_install_implemented": False, "boot_once_signed_verified": bool(signed), "image_unchanged": True, "cases": evidence,
    }, indent=2) + "\n")
    print("PASS: signed candidate booted once; wrong signatures, rollback offer, bad payload and no approval preserved the original."
          if signed else "PASS: manual pinned download, damaged download refusal, offline boot, USB unchanged.")


if __name__ == "__main__":
    main()
