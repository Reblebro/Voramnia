from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import thinkpad_input_report as report


class InputTest(unittest.TestCase):
    def test_only_builtin_roles_and_allowlisted_drivers_are_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            klass = root / "class/input"
            klass.mkdir(parents=True)
            cases = [
                ("AT Translated Set 2 keyboard", "0011", "atkbd"),
                ("Synaptics TM0000 Touchpad", "001d", "rmi4_smbus"),
                ("Axl private Bluetooth keyboard", "0005", "hid-generic"),
                ("Built-in Other Doodad", "0019", "private_driver"),
                ("Private text touchpad", "0018", "private_driver"),
            ]
            for i, (name, bus, driver) in enumerate(cases):
                parent = root / "devices" / str(i)
                path = parent / "input" / f"input{i}"
                (path / "id").mkdir(parents=True)
                (path / "name").write_text(name)
                (path / "id/bustype").write_text(bus)
                (parent / "driver").symlink_to(root / "drivers" / driver)
                (klass / path.name).symlink_to(path)
            self.assertEqual(report.collect(root), [
                ("keyboard", "i8042/PS2", "atkbd"),
                ("touchpad", "I2C", "not identified"),
                ("touchpad", "RMI", "rmi4_smbus"),
            ])


if __name__ == "__main__":
    unittest.main()
