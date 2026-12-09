from pathlib import Path
from tempfile import TemporaryDirectory
import json
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from voramnia_wifi_baseline import report


def spare(root, port, name):
    p = port / name
    p.mkdir()
    for file, data in (("vendor", "0x8086"), ("device", "0x24fd"), ("class", "0x028000")):
        (p / file).write_text(data)
    (root / "bus/pci/devices" / name).symlink_to(p)
    return p


with TemporaryDirectory() as d:
    sysfs = Path(d) / "sys"
    driver = sysfs / "bus/pci/drivers/iwlwifi"
    (sysfs / "bus/pci/devices").mkdir(parents=True)
    driver.mkdir(parents=True)
    port = sysfs / "devices/pci0000:00/0000:00:1c.0"
    port.mkdir(parents=True)
    (port / "class").write_text("0x060400")
    (port / "aer_rootport_total_err_fatal").write_text("4")
    assert report(sysfs)["status"] == "NO 8265"
    p = spare(sysfs, port, "0000:02:00.0")
    (p / "driver").symlink_to(driver)
    (p / "current_link_speed").write_text("5.0 GT/s PCIe\n")
    (p / "aer_dev_correctable").write_text("Receiver Error 1\nTOTAL_ERR_COR 12\n")
    (p / "aer_dev_nonfatal").write_text("TOTAL_ERR_NONFATAL 2\nTOTAL_ERR_NONFATAL 9\n")
    (p / "aer_dev_fatal").write_text("TOTAL_ERR_FATAL 0\n")
    (p / "max_link_speed").write_text("untrusted private string\n")
    (p / "net").mkdir()
    (p / "net/sensitive-interface").mkdir()
    q = report(sysfs)
    assert q["status"] == "8265 FOUND" and q["iwlwifi_bound"]
    assert q["adapter"]["current_link"] == "5.0 GT/s PCIe"
    assert q["adapter"]["maximum_link"] is None
    assert q["adapter"]["correctable"] == 12 and q["adapter"]["nonfatal"] is None
    assert q["adapter"]["fatal"] == 0 and q["upstream_port"]["root_fatal"] == "4"
    assert "untrusted" not in json.dumps(q) and "interface" not in json.dumps(q)
    assert p.name not in json.dumps(q) and port.name not in json.dumps(q)
    (port / "class").write_text("0x010000")
    assert report(sysfs)["upstream_port"] is None
    outside = Path(d) / "outside"
    outside.mkdir()
    for f in ["vendor", "device", "class"]:
        (outside / f).write_text((p / f).read_text())
    (sysfs / "bus/pci/devices/0000:05:00.0").symlink_to(outside)
    assert report(sysfs)["status"] == "8265 FOUND"
    spare(sysfs, port, "0000:03:00.0")
    assert report(sysfs)["status"] == "MULTIPLE 8265 CARDS"
    assert report(Path(d) / "missing")["status"] == "SYSFS NOT AVAILABLE"
print("PASS: exact 8265, upstream bridge, malformed/oversized/private fields refused, unavailable counters remain unknown")
