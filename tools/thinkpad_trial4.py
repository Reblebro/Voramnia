#!/usr/bin/env python3
"""Inspect or explicitly apply the fixed, signed Trial 4 bundle from Pop!_OS."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

import thinkpad_usb as usb

KEY_HASH = "d8f2c5d078e2cf382bfa4e501664697aacb9dda844207dc51a83cb2762874c18"
EFI_HASH = "6f25f3439b19b5a4cd0a5c555014d1d024c48fe8261f38bca20c4402ac7ac2c3"


def locate_trial_usb():
    try:
        listing = usb.command("findmnt", "--json", "--list", "-t", "vfat", "-o", "TARGET")
    except subprocess.CalledProcessError as err:
        if err.returncode != 1:
            raise
        listing = b'{"filesystems":[]}'
    matches = []
    for entry in json.loads(listing)["filesystems"] or []:
        target = Path(entry["target"])
        try:
            if not (target / usb.DATA / "FACTORY.TXT").is_file():
                continue
            matches.append(usb.check_target(target))
        except (OSError, ValueError, subprocess.SubprocessError):
            continue
    if len(matches) != 1:
        if matches:
            raise ValueError("More than one Voramnia USB is mounted. Unplug the extras and retry.")
        raise ValueError("No mounted Voramnia USB found. Open the VORAMNIA volume in Files, then retry.")
    return matches[0]


def run(kit, status_only, ask=input, tell=print):
    mount = locate_trial_usb()
    version = usb.manage(mount, "status")
    tell(f"Voramnia USB: {mount} | active Trial {version}")
    if status_only or version == 4:
        return
    if version != 3:
        raise ValueError("This guided installer expects Trial 3. No update was applied.")

    public = kit / "TRIAL-4-KEY.DER"
    update = kit / "04-update"
    trusted = usb.key(public)
    if usb.digest(trusted) != KEY_HASH:
        raise ValueError("Wrong Trial 4 signing key")
    package = usb.bundle(update, trusted)
    if package[:2] != (4, EFI_HASH):
        raise ValueError("Wrong Trial 4 package")
    if ask("Type UPDATE to replace only the Voramnia boot file on that USB: ") != "UPDATE":
        tell("Canceled. No update was applied.")
        return

    if locate_trial_usb() != mount or usb.manage(mount, "status") != 3:
        raise ValueError("The mounted trial USB changed. No update was applied.")
    installed = usb.manage(mount, "apply-pinned", update, public, KEY_HASH, EFI_HASH)
    if installed != 4 or usb.manage(mount, "status") != 4:
        raise ValueError("Trial 4 could not be confirmed; do not reboot into the USB yet.")
    tell("Trial 4 verified on the USB. Safely eject it, reconnect it, and use F12 on restart.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--status", action="store_true", help="Show the installed trial without applying an update")
    args = parser.parse_args()
    try:
        if os.geteuid() == 0:
            raise ValueError("Run this from your normal Pop!_OS account, without sudo")
        if not args.status and not sys.stdin.isatty():
            raise ValueError("Use an interactive terminal so you can confirm the USB")
        run(Path(__file__).resolve().parent, args.status)
    except (OSError, ValueError, subprocess.SubprocessError, KeyError, EOFError) as err:
        parser.exit(1, f"Voramnia USB: {err}\n")


if __name__ == "__main__":
    main()
