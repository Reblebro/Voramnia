#!/usr/bin/env python3
"""Decode Trial 5 gate screenshots. Test-only dependencies: Pillow and zxing-cpp."""
import argparse
import json
from pathlib import Path

from PIL import Image
import zxingcpp

CASES = {
    "firmware_letter": ("firmware-diagnostic/desktop.ppm", {"PS2": "1", "EFIKEY": "2"}),
    "native_idle": ("desktop-input/before-input.ppm", {"PS2": "1", "KEY": "0", "MOUSE": "0"}),
    "native_input": ("desktop-input/after-input.ppm", {"PS2": "1", "KEY": "1", "MOUSE": "1"}),
    "no_8042": ("no-8042/no-8042-heartbeat.ppm", {"PS2": "0", "KEY": "0", "MOUSE": "0"}),
}
FIELDS = {"RSDP", "FADT", "PS2", "EFIKEY", "EFIPTR", "KEY", "MOUSE", "USB", "NET"}


def decoded(path, partial):
    with Image.open(path) as im:
        code = zxingcpp.read_barcode(im, formats=zxingcpp.BarcodeFormat.QRCode)
    if not code:
        raise RuntimeError(f"No readable boot report in {path.name}")
    label, *parts = code.text.split()
    fields = dict(item.split("=", 1) for item in parts)
    if (label != "VORA5" or set(fields) != FIELDS or len(parts) != len(FIELDS)
            or any(value not in ("0", "1", "2", "3") for value in fields.values())
            or any(fields[key] != value for key, value in partial.items())):
        raise RuntimeError(f"Unexpected report fields in {path.name}")
    return fields


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gate_directory", type=Path)
    a = parser.parse_args()
    reports = {name: decoded(a.gate_directory / path, expected)
               for name, (path, expected) in CASES.items()}
    print(json.dumps({"decoder": "ZXing-C++", "source": "QEMU framebuffer",
                      "physical_thinkpad": False, "reports": reports}, indent=2))


if __name__ == "__main__":
    main()
