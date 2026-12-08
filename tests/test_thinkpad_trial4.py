import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import thinkpad_trial4 as trial


class Trial4Gate(unittest.TestCase):
    mount = Path("/media/owner/VORAMNIA")

    @patch.object(trial.usb, "check_target")
    @patch.object(trial.usb, "command")
    @patch.object(Path, "is_file", return_value=True)
    def test_find_only_one_checked_target(self, _, command, checked):
        command.return_value = json.dumps({"filesystems": [{"target": str(self.mount)}]})
        checked.return_value = self.mount
        self.assertEqual(trial.locate_trial_usb(), self.mount)
        command.return_value = json.dumps({"filesystems": [
            {"target": str(self.mount)}, {"target": "/media/owner/VORAMNIA2"}]})
        with self.assertRaisesRegex(ValueError, "More than one"):
            trial.locate_trial_usb()
        checked.side_effect = ValueError("Not USB")
        with self.assertRaisesRegex(ValueError, "No mounted"):
            trial.locate_trial_usb()

    def exercise(self, answer, install, change=False, current=3, status=False):
        messages = []
        kit = Path("/tmp/kit")
        with (patch.object(trial, "locate_trial_usb", side_effect=[self.mount,
                   self.mount / "moved" if change else self.mount]),
              patch.object(trial.usb, "manage", side_effect=[current, 3, 4, 4]) as manage,
              patch.object(trial.usb, "key", return_value=b"trusted"),
              patch.object(trial.usb, "digest", return_value=trial.KEY_HASH),
              patch.object(trial.usb, "bundle", return_value=(4, trial.EFI_HASH))):
            if change:
                with self.assertRaisesRegex(ValueError, "changed"):
                    trial.run(kit, status, lambda _: answer, messages.append)
            else:
                trial.run(kit, status, lambda _: answer, messages.append)
            actions = [call.args[1] for call in manage.call_args_list]
            if install:
                self.assertEqual(actions, ["status", "status", "apply-pinned", "status"])
                self.assertIn("verified", messages[-1])
            else:
                self.assertEqual(actions, ["status"])

    def test_confirmation_and_readback(self):
        self.exercise("UPDATE", True)

    def test_cancel_does_not_apply(self):
        self.exercise("no", False)

    def test_discovery_is_rechecked(self):
        self.exercise("UPDATE", False, change=True)

    def test_already_installed_does_not_apply(self):
        self.exercise("UPDATE", False, current=4)

    def test_status_does_not_apply(self):
        self.exercise("UPDATE", False, status=True)


if __name__ == "__main__":
    unittest.main()
