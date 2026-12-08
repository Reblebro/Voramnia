#!/usr/bin/env python3
"""Read built-in input transport and known driver names. No sudo or network."""
from pathlib import Path

BUSES = {"0011": "i8042/PS2", "0018": "I2C", "0019": "host", "001b": "SPI",
         "001d": "RMI", "001e": "Intel sensor hub"}
KNOWN = {"i8042", "atkbd", "psmouse", "i2c_hid", "i2c_hid_acpi", "hid-multitouch",
         "hid-generic", "rmi4_smbus", "rmi4_f11", "rmi4_f12", "rmi4_f03", "rmi4_physical"}


def device_role(name):
    name = name.casefold()
    if "trackpoint" in name:
        return "trackpoint"
    if "touchpad" in name or "glidepoint" in name:
        return "touchpad"
    if "keyboard" in name:
        return "keyboard"
    return None


def current_drivers(start, devices):
    result = []
    for node in (start, *start.parents):
        if not node.is_relative_to(devices):
            break
        link = node / "driver"
        if link.is_symlink():
            label = link.resolve().name
            if label in KNOWN and label not in result:
                result.append(label)
    return result


def collect(sys=Path("/sys")):
    out = set()
    for entry in (sys / "class/input").glob("input[0-9]*"):
        try:
            role = device_role((entry / "name").read_text().strip())
            bus = BUSES.get((entry / "id/bustype").read_text().strip().lower())
            dev = entry.resolve(strict=True)
            if not role or not bus or not dev.is_relative_to(sys / "devices"):
                continue
            drivers = current_drivers(dev, sys / "devices")
            out.add((role, bus, ",".join(drivers) or "not identified"))
        except (OSError, UnicodeError):
            continue
    return sorted(out)


if __name__ == "__main__":
    print("Voramnia built-in input inventory")
    rows = collect()
    for role, bus, drivers in rows:
        print(f"{role}: {bus}; driver: {drivers}")
    if not rows:
        print("No supported built-in input entry identified from sysfs.")
