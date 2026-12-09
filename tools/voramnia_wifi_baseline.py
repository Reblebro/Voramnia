#!/usr/bin/env python3
"""Print a small, read-only Intel 8265 baseline from a running Linux system.

No root access, network requests, MAC addresses, SSIDs, passwords, or logs.
The counts describe the current Linux boot, not the earlier Voramnia boot.
"""
import json
from pathlib import Path
import re
import sys


def field(path, bound=256):
    try:
        with path.open("rb") as f:
            raw = f.read(bound + 1)
        return raw.decode("ascii").strip() if len(raw) <= bound else None
    except (OSError, UnicodeError):
        return None


def value(path, pattern):
    raw = field(path)
    return raw if raw is not None and re.fullmatch(pattern, raw) else None


def devices(sysfs):
    root = (sysfs / "devices").resolve()
    result = set()
    for entry in (sysfs / "bus/pci/devices").iterdir():
        if not re.fullmatch(r"[0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\.[0-7]", entry.name):
            continue
        try:
            device = entry.resolve(strict=True)
            if not device.is_relative_to(root):
                continue
        except (OSError, RuntimeError):
            continue
        if (field(device / "vendor"), field(device / "device"), field(device / "class")) == (
            "0x8086", "0x24fd", "0x028000"
        ):
            result.add(device)
    return result


def aer_count(path, name):
    raw = field(path, 8192)
    if raw is None:
        return None
    matches = re.findall(r"^" + re.escape(name) + r"[ \t]+([0-9]{1,20})$", raw, re.MULTILINE)
    return int(matches[0]) if len(matches) == 1 else None


def snapshot(path, bridge=False):
    speed = r"[0-9]{1,3}(?:\.[0-9]{1,2})? GT/s(?: PCIe)?"
    width = r"(?:1|2|4|8|12|16|32)"
    return {
        "current_link": value(path / "current_link_speed", speed),
        "current_width": value(path / "current_link_width", width),
        "maximum_link": value(path / "max_link_speed", speed),
        "maximum_width": value(path / "max_link_width", width),
        "runtime_power": value(path / "power/runtime_status", r"active|suspended|suspending|resuming|unsupported"),
        "device_power": value(path / "power_state", r"D0|D1|D2|D3hot|D3cold|unknown"),
        "correctable": aer_count(path / "aer_dev_correctable", "TOTAL_ERR_COR"),
        "nonfatal": aer_count(path / "aer_dev_nonfatal", "TOTAL_ERR_NONFATAL"),
        "fatal": aer_count(path / "aer_dev_fatal", "TOTAL_ERR_FATAL"),
        **({
            "root_correctable": value(path / "aer_rootport_total_err_cor", r"[0-9]{1,20}"),
            "root_nonfatal": value(path / "aer_rootport_total_err_nonfatal", r"[0-9]{1,20}"),
            "root_fatal": value(path / "aer_rootport_total_err_fatal", r"[0-9]{1,20}"),
        } if bridge else {}),
    }


def report(sysfs=Path("/sys")):
    result = {"report": "VORA-LINUX-PCIE1"}
    try:
        matches = devices(sysfs)
    except OSError:
        return {**result, "status": "SYSFS NOT AVAILABLE"}
    if len(matches) != 1:
        return {**result, "status": "NO 8265" if not matches else "MULTIPLE 8265 CARDS"}
    card = matches.pop()
    driver = card / "driver"
    expected = (sysfs / "bus/pci/drivers/iwlwifi")
    try:
        bound = driver.is_symlink() and driver.resolve(strict=True) == expected.resolve(strict=True)
    except (OSError, RuntimeError):
        bound = False
    parent = card.parent
    upstream_bridge = (field(parent / "class"), parent.name)         if parent.is_relative_to((sysfs / "devices").resolve()) else (None, "")
    peer = (upstream_bridge[0] == "0x060400" and
            re.fullmatch(r"[0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\.[0-7]", upstream_bridge[1]))
    return {**result, "status": "8265 FOUND", "iwlwifi_bound": bound,
            "adapter": snapshot(card), "upstream_port": snapshot(parent, bridge=True) if peer else None}


if __name__ == "__main__":
    if len(sys.argv) != 1:
        sys.exit("Usage: python3 voramnia_wifi_baseline.py")
    print(json.dumps(report(), indent=2))
