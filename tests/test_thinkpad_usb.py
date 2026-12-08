#!/usr/bin/env python3
import pathlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
import thinkpad_usb as usb


class ThinkPadUsb(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = pathlib.Path(self.tmp.name)
        self.usb = self.root / "stick"
        self.usb.mkdir()
        self.keys = [self.make_key(str(i)) for i in range(2)]
        self.v1 = self.package(1)
        self.v2 = self.package(2)

    def make_key(self, name):
        secret = self.root / (name + ".pem")
        public = self.root / (name + ".der")
        usb.command("openssl", "genpkey", "-algorithm", "ED25519", "-out", secret)
        usb.command("openssl", "pkey", "-in", secret, "-pubout", "-outform", "DER", "-out", public)
        return secret, public, usb.digest(public.read_bytes())

    def package(self, version, signer=0, name=None):
        folder = self.root / (name or f"v{version}")
        folder.mkdir()
        payload = bytearray(256)
        payload[:2] = b"MZ"
        struct.pack_into("<I4x", payload, 60, 64)
        payload[64:68] = b"PE\0\0"
        struct.pack_into("<H", payload, 68, 0x8664)
        struct.pack_into("<H", payload, 84, 112)
        struct.pack_into("<H", payload, 88, 0x20B)
        struct.pack_into("<H", payload, 156, 10)
        struct.pack_into("<I", payload, 244, version)
        (folder / "BOOTX64.EFI").write_bytes(payload)
        (folder / "manifest.bin").write_bytes(usb.make_manifest(payload, version))
        usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", self.keys[signer][0],
                    "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")
        return folder

    def setup_trial(self):
        return usb.setup(self.usb, self.v1, *self.keys[0][1:])

    def active(self):
        return (self.usb / usb.BOOT).read_bytes()

    def test_update_reject_downgrade_and_restore_after_interruption(self):
        keep = self.usb / "KEEP.TXT"
        keep.write_bytes(b"An owner's unrelated USB file")
        self.assertEqual(self.setup_trial(), 1)
        original = self.active()
        self.assertEqual(usb.manage(self.usb, "apply", self.v2), 2)
        newer = self.active()
        self.assertNotEqual(original, newer)
        self.assertEqual(usb.manage(self.usb, "status"), 2)
        with self.assertRaisesRegex(ValueError, "Not newer"):
            usb.manage(self.usb, "apply", self.v1)
        (self.usb / usb.BOOT).unlink()
        self.assertEqual(usb.manage(self.usb, "rollback"), 1)
        self.assertEqual(self.active(), original)
        self.assertEqual(keep.read_bytes(), b"An owner's unrelated USB file")

    def test_wrong_signature_and_tampering_leave_boot_bytes_unchanged(self):
        self.setup_trial()
        old = self.active()
        wrong = self.package(3, signer=1)
        with self.assertRaisesRegex(ValueError, "signature rejected"):
            usb.manage(self.usb, "apply", wrong)
        payload = self.v2 / "BOOTX64.EFI"
        payload.write_bytes(payload.read_bytes()[:-1] + b"!")
        with self.assertRaisesRegex(ValueError, "payload hash"):
            usb.manage(self.usb, "apply", self.v2)
        self.assertEqual(self.active(), old)

    def test_owner_enrollment_preserves_factory_and_removes_trial_update_authority(self):
        self.setup_trial()
        self.assertEqual(usb.manage(self.usb, "apply", self.v2), 2)
        self.assertEqual(usb.manage(self.usb, "enroll", new_key=self.keys[1][1],
                                    fingerprint=self.keys[1][2]), 2)
        self.assertEqual(usb.manage(self.usb, "status"), 2)
        with self.assertRaisesRegex(ValueError, "signature rejected"):
            usb.manage(self.usb, "apply", self.package(3))
        self.assertEqual(usb.manage(self.usb, "apply", self.package(4, signer=1)), 4)
        self.assertEqual(usb.manage(self.usb, "rollback"), 1)
        self.assertEqual(usb.manage(self.usb, "status"), 1)
        self.assertEqual(usb.manage(self.usb, "apply", self.root / "v4"), 4)

    def test_one_off_approval_is_bound_to_key_and_payload(self):
        self.setup_trial()
        old = self.active()
        key, fingerprint = self.keys[1][1:]
        candidate = self.package(3, signer=1)
        sha = usb.digest((candidate / "BOOTX64.EFI").read_bytes())
        with self.assertRaisesRegex(ValueError, "fingerprint"):
            usb.manage(self.usb, "apply-pinned", candidate, key, "0" * 64, sha)
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            usb.manage(self.usb, "apply-pinned", candidate, key, fingerprint, "0" * 64)
        self.assertEqual(self.active(), old)
        self.assertEqual(usb.manage(self.usb, "apply-pinned", candidate, key, fingerprint, sha), 3)
        self.assertEqual(usb.manage(self.usb, "status"), 3)
        with self.assertRaisesRegex(ValueError, "signature rejected"):
            usb.manage(self.usb, "apply", self.package(4, signer=1))
        self.assertEqual(usb.manage(self.usb, "rollback"), 1)

    def test_one_off_approval_cannot_override_an_enrolled_owner(self):
        self.setup_trial()
        key, fingerprint = self.keys[1][1:]
        usb.manage(self.usb, "enroll", new_key=key, fingerprint=fingerprint)
        with self.assertRaisesRegex(ValueError, "owner signing key"):
            usb.manage(self.usb, "apply-pinned", self.v2, key, fingerprint, "0" * 64)
        self.assertEqual(usb.manage(self.usb, "status"), 1)

    def test_boot_cannot_switch_if_activation_rename_fails(self):
        self.setup_trial()
        old = self.active()
        actual = usb.os.replace
        def fail_boot(source, dest):
            if dest == self.usb / usb.BOOT:
                raise OSError("injected fail")
            return actual(source, dest)
        with patch.object(usb.os, "replace", fail_boot):
            with self.assertRaisesRegex(OSError, "injected fail"):
                usb.manage(self.usb, "apply", self.v2)
        self.assertEqual(self.active(), old)
        self.assertEqual(usb.manage(self.usb, "apply", self.v2), 2)

    def test_reject_existing_boot_tree_wrong_fingerprint_and_non_usb_location(self):
        (self.usb / "EFI").mkdir()
        with self.assertRaisesRegex(ValueError, "dedicated USB"):
            self.setup_trial()
        self.assertFalse((self.usb / usb.DATA).exists())
        with self.assertRaisesRegex(ValueError, "fingerprint"):
            usb.setup(self.usb, self.v1, self.keys[0][1], "0" * 64)
        with self.assertRaisesRegex(ValueError, "/media"):
            usb.check_target(self.usb)


if __name__ == "__main__":
    unittest.main()
