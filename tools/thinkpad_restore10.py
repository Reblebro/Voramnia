#!/usr/bin/env python3
"""Restore the authenticated Trial 10 boot file from the existing Voramnia USB."""
import argparse
import os
import stat
import subprocess
import sys

from thinkpad_trial4 import locate_trial_usb
import thinkpad_usb as usb

TRIAL10 = "7afefa3454c23971aa272c28a32657bcbb55408ffc10723ea4ec0cd4cbdf102f"
TRIAL10_KEY = "a823231f2d5ee67b4fd3642ffe82965a8b65c4f581daaafe0063ffb16c2d8690"
CONFIRM = "RESTORE TRIAL 10"


def recovery_read(mount):
    root = usb.folder(mount / usb.DATA)
    marker = usb.read(root / "FACTORY.TXT", 128).decode("ascii").splitlines()
    if len(marker) != 2 or marker[0] != usb.MARK:
        raise ValueError("Not an initialized Voramnia USB")
    usb.identify(root, marker[1], usb.key(root / "KEY.DER"))
    bootdir = usb.folder(usb.folder(mount / "EFI") / "BOOT")
    stored = usb.folder(usb.folder(root / "VERSIONS") / TRIAL10)
    public = usb.key(stored / "PIN.DER")
    if usb.digest(public) != TRIAL10_KEY:
        raise ValueError("The stored Trial 10 key does not match")
    version, sha, payload, _, _ = usb.bundle(stored, public)
    if (version, sha) != (10, TRIAL10):
        raise ValueError("The stored signed Trial 10 payload does not match")
    boot = bootdir / usb.BOOT.name
    return boot, payload


def run(ask=input, tell=print):
    mount = locate_trial_usb()
    medium = mount.stat().st_dev
    boot, prior = recovery_read(mount)
    tell(f"Verified Trial 10 recovery copy on {mount}")
    if os.path.lexists(boot):
        attributes = boot.lstat()
        if not stat.S_ISREG(attributes.st_mode):
            raise ValueError("Expected a regular boot file")
        if attributes.st_size <= usb.LIMIT and usb.digest(usb.read(boot, usb.LIMIT)) == TRIAL10:
            tell("Trial 10 is already the boot file. No changes.")
            return False
    if ask(f"Type {CONFIRM} to replace only that USB's boot file: ") != CONFIRM:
        tell("Canceled. No changes.")
        return False
    if mount != locate_trial_usb() or medium != mount.stat().st_dev:
        raise ValueError("The mounted Voramnia USB changed")
    with usb.lock(usb.folder(mount / usb.DATA)):
        current, payload = recovery_read(mount)
        if (current != boot or payload != prior or mount != locate_trial_usb()
                or medium != mount.stat().st_dev):
            raise ValueError("The mounted USB or verified copy changed")
        usb.write_atomically(boot, payload)
        if usb.digest(usb.read(boot, usb.LIMIT)) != TRIAL10:
            raise ValueError("Recovery readback failed; do not boot the USB yet")
    tell("Trial 10 restored and verified. Eject the USB before rebooting.")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    try:
        if os.geteuid() == 0 or not sys.stdin.isatty():
            raise ValueError("Run in a normal interactive Pop!_OS terminal, without sudo")
        run()
    except (OSError, ValueError, subprocess.SubprocessError, KeyError, EOFError) as err:
        parser.exit(1, f"Voramnia USB: {err}\n")


if __name__ == "__main__":
    main()
