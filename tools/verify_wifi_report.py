#!/usr/bin/env python3
"""Read and validate the offline Wi-Fi diagnostics QR from a local image."""
import argparse
import json
import re

from PIL import Image
import zxingcpp


PATTERN = re.compile(r"VORA-WIFI1 T=(\d{2}) R=(\d{2}) N=(\d{2}) O=(\d{2}) "
                     r"D=(\d{2}) C=(\d{2}) X=(\d{2}) P=(\d{2}) S=(\d{2})")
HANDOFF_PATTERN = re.compile(r"VORA-WIFI2 T=11 H=(0[012]) R=([0-9]{2})")
HANDOFF = ("NOT RELEASED", "RELEASE VERIFIED", "RESTART REQUIRED")
RESULTS = ("NOT RUN", "CLOCK READY", "CLOCK TIMEOUT", "CARD NOT FOUND",
           "MATCH AMBIGUOUS", "BAR UNAVAILABLE", "ACCESS FAILED", "RESTART NEEDED",
           "TEST UNAVAILABLE", "FIRMWARE OWNER", "DMA ENABLED", "MAC BUSY",
           "CLAIM REFUSED", "EFI WLAN ACTIVE", "OWNER UNKNOWN")


def decode(path):
    with Image.open(path) as frame:
        code = zxingcpp.read_barcode(frame, formats=zxingcpp.BarcodeFormat.QRCode)
    if not code:
        raise ValueError("No supported offline Wi-Fi report in the image")
    if match := HANDOFF_PATTERN.fullmatch(code.text):
        handoff, result = map(int, match.groups())
        if (not 0 < result < len(RESULTS) or (handoff == 2 and result != 7)
                or (handoff == 0 and result not in (3, 4, 8, 9))):
            raise ValueError("Unsupported Trial 11 handoff result")
        return {"trial": 11, "handoff": HANDOFF[handoff], "result": RESULTS[result],
                "raw_report": code.text}
    if not (match := PATTERN.fullmatch(code.text)):
        raise ValueError("No supported offline Wi-Fi report in the image")
    trial, result, matches, known, drivers, children, exclusive, pci, svc = map(int, match.groups())
    if not (trial == 10 and 0 < result < len(RESULTS) and known < 2 and pci < 8 and svc < 8):
        raise ValueError("Unsupported Wi-Fi report values")
    return {"trial": trial, "result": RESULTS[result], "matching_cards": matches,
            "ownership_list_known": bool(known), "driver_entries": drivers, "child_entries": children,
            "exclusive_entries": exclusive, "pci_command_readable": bool(pci & 1),
            "memory_decode": bool(pci & 2) if pci & 1 else None,
            "bus_master_enabled": bool(pci & 4) if pci & 1 else None,
            "controller_linked_wifi": bool(svc & 1), "controller_linked_wifi2": bool(svc & 2),
            "controller_linked_snp": bool(svc & 4), "raw_report": code.text}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("image")
    print(json.dumps(decode(cli.parse_args().image), indent=2))
