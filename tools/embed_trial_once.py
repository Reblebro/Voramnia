#!/usr/bin/env python3
"""Pin the exact Trial 10 EFI and a reviewed candidate in the USB chooser."""
import argparse
from pathlib import Path

import thinkpad_usb as usb

TRIAL10 = "7afefa3454c23971aa272c28a32657bcbb55408ffc10723ea4ec0cd4cbdf102f"


def pinned(path, sha):
    content = usb.read(path, usb.LIMIT)
    usb.validate_efi(content)
    if usb.digest(content) != sha:
        raise ValueError(f"Wrong SHA-256: {path.name}")
    return content


def array(name, content):
    lines = [f"static const unsigned char {name}[] = {{"]
    for i in range(0, len(content), 16):
        lines.append("    " + ",".join(f"0x{x:02x}" for x in content[i:i+16]) + ",")
    return "\n".join(lines + ["};", ""])


def render(stable, test, test_sha):
    base = pinned(stable, TRIAL10)
    trial = pinned(test, test_sha)
    if base == trial:
        raise ValueError("The candidate must be distinct from Trial 10")
    if len(base) + len(trial) > usb.LIMIT - 65536:
        raise ValueError("The two images do not fit in the signed USB chooser limit")
    result = ["/* generated: two content-pinned EFI applications */\n"]
    for name, contents, sha in (("stable", base, TRIAL10), ("test", trial, test_sha)):
        result += [array(name+"_image", contents), array(name+"_sha", bytes.fromhex(sha))]
    return "".join(result)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stable", required=True, type=Path)
    ap.add_argument("--test", required=True, type=Path)
    ap.add_argument("--test-sha256", required=True)
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    try:
        contents = render(a.stable, a.test, a.test_sha256)
        # Never leave a partial generated header after a build interruption.
        usb.write_atomically(a.out, contents.encode("ascii"))
    except (OSError, ValueError) as e:
        ap.exit(1, f"recovery chooser: {e}\n")


if __name__ == "__main__":
    main()
