#!/usr/bin/env python3
"""Prove the in-Voramnia signed USB update transaction on disposable fixtures.

Uses the existing thinkpad_usb.py VORAUSB1 package/key/layout code for the
fixture and the compiled Voramnia updater for verification, staging, apply,
and factory restore. No block device or network is touched.
"""
import hashlib
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import thinkpad_usb as usb

DRIVER = ROOT / "build" / "signed_update_host"
RESULT = re.compile(r"STATUS=(\S+) VERSION=(\d+) ACTIVE=(\d+) FACTORY=(\d+) SHA=([0-9a-f]*)")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def make_pe(tag):
    payload = bytearray(320)
    payload[:2] = b"MZ"
    struct.pack_into("<I4x", payload, 60, 64)
    payload[64:68] = b"PE\0\0"
    struct.pack_into("<H", payload, 68, 0x8664)
    struct.pack_into("<H", payload, 84, 112)
    struct.pack_into("<H", payload, 88, 0x20B)
    struct.pack_into("<H", payload, 156, 10)
    struct.pack_into("<I", payload, 244, tag)
    return bytes(payload)


def make_key(folder, name):
    private = folder / (name + ".pem")
    public = folder / (name + ".der")
    usb.command("openssl", "genpkey", "-algorithm", "ED25519", "-out", private)
    usb.command("openssl", "pkey", "-in", private, "-pubout", "-outform", "DER", "-out", public)
    return private, public, usb.digest(public.read_bytes())


def package(folder, version, private, payload, valid_pe=True):
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    (folder / "BOOTX64.EFI").write_bytes(payload)
    if valid_pe:
        manifest = usb.make_manifest(payload, version)
    else:
        manifest = usb.HEADER.pack(usb.TARGET, version, len(payload), hashlib.sha256(payload).digest())
    (folder / "manifest.bin").write_bytes(manifest)
    usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")
    return folder


def put_incoming(root, bundle):
    incoming = root / "VORAMNIA" / "INCOMING"
    if incoming.exists():
        shutil.rmtree(incoming)
    incoming.mkdir(parents=True)
    for name in ("BOOTX64.EFI", "manifest.bin", "manifest.sig"):
        (incoming / name).write_bytes((bundle / name).read_bytes())
    return incoming


def verify_rejected_unchanged(root, bundle, expected_status, active_bytes, factory_snapshot, **driver_args):
    put_incoming(root, bundle)
    result = run_driver(root, "stage", **driver_args)
    assert result["status"] == expected_status, (expected_status, result)
    assert (root / usb.BOOT).read_bytes() == active_bytes
    assert_factory_unchanged(root, factory_snapshot)
    sha = digest((bundle / "BOOTX64.EFI").read_bytes())
    assert not (root / "VORAMNIA" / "VERSIONS" / sha).exists()


def run_driver(root, *args, tear=None, free_bytes=None):
    cmd = [str(DRIVER), "--root", str(root)]
    if tear:
        cmd += ["--tear", tear]
    if free_bytes is not None:
        cmd += ["--free-bytes", str(free_bytes)]
    cmd += list(args)
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (cmd, result.returncode, result.stdout, result.stderr)
    match = RESULT.search(result.stdout)
    assert match, result.stdout
    return {"status": match.group(1), "version": int(match.group(2)),
            "active": int(match.group(3)), "factory": int(match.group(4)),
            "sha": match.group(5), "text": result.stdout.splitlines()[-1]}


def tree_digest(folder):
    return {str(path.relative_to(folder)): digest(path.read_bytes())
            for path in sorted(folder.rglob("*")) if path.is_file()}


def snapshot_factory(root):
    marker = (root / "VORAMNIA" / "FACTORY.TXT").read_bytes().splitlines()
    assert len(marker) == 2 and marker[0] == b"VORAMNIA-USB-1"
    factory_sha = marker[1].decode("ascii")
    versions = root / "VORAMNIA" / "VERSIONS" / factory_sha
    return {
        "marker": (root / "VORAMNIA" / "FACTORY.TXT").read_bytes(),
        "versions": tree_digest(versions),
        "key": (root / "VORAMNIA" / "KEY.DER").read_bytes(),
        "owner": (root / "VORAMNIA" / "OWNER.DER").read_bytes(),
        "factory_version": factory_sha,
    }


def assert_factory_unchanged(root, snapshot):
    marker = (root / "VORAMNIA" / "FACTORY.TXT").read_bytes()
    assert marker == snapshot["marker"]
    assert (root / "VORAMNIA" / "KEY.DER").read_bytes() == snapshot["key"]
    assert (root / "VORAMNIA" / "OWNER.DER").read_bytes() == snapshot["owner"]
    versions = root / "VORAMNIA" / "VERSIONS" / snapshot["factory_version"]
    assert tree_digest(versions) == snapshot["versions"]


def snapshot_all(root):
    return tree_digest(root)


with tempfile.TemporaryDirectory(prefix="vora-signed-update-") as tmp:
    temp = pathlib.Path(tmp)
    root = temp / "usb"
    root.mkdir()
    keys = {name: make_key(temp, name) for name in ("factory", "owner", "other")}
    factory_payload = make_pe(10)
    factory_bundle = package(temp / "factory", 10, keys["factory"][0], factory_payload)
    usb.setup(root, factory_bundle, keys["factory"][1], keys["factory"][2])
    usb.manage(root, "enroll", new_key=keys["owner"][1], fingerprint=keys["owner"][2])
    assert usb.manage(root, "status") == 10
    initial_active = (root / usb.BOOT).read_bytes()
    factory_snapshot = snapshot_factory(root)

    # Read-only inspection must not write even when a valid signed package exists.
    before = snapshot_all(root)
    assert run_driver(root, "inspect")["status"] == "SU_ABSENT"
    assert snapshot_all(root) == before
    valid = package(temp / "valid", 12, keys["owner"][0], make_pe(12))
    put_incoming(root, valid)
    before = snapshot_all(root)
    inspected = run_driver(root, "inspect")
    assert (inspected["status"], inspected["version"], inspected["active"], inspected["factory"]) == ("SU_OK", 12, 10, 10)
    assert snapshot_all(root) == before

    # Every bad package is refused without touching the active or factory copy.
    owner_path = root / "VORAMNIA" / "OWNER.DER"
    saved_owner = owner_path.read_bytes()
    owner_path.write_bytes(b"bad key")
    assert run_driver(root, "stage")["status"] == "SU_BAD_KEY"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert not (root / "VORAMNIA" / "VERSIONS" / digest((valid / "BOOTX64.EFI").read_bytes())).exists()
    owner_path.write_bytes(saved_owner)
    assert_factory_unchanged(root, factory_snapshot)
    unsigned = package(temp / "unsigned", 13, keys["owner"][0], make_pe(13))
    (unsigned / "manifest.sig").unlink()
    # put_incoming copies a fixed file list, so recreate without signature.
    incoming = root / "VORAMNIA" / "INCOMING"
    shutil.rmtree(incoming); incoming.mkdir()
    (incoming / "BOOTX64.EFI").write_bytes((unsigned / "BOOTX64.EFI").read_bytes())
    (incoming / "manifest.bin").write_bytes((unsigned / "manifest.bin").read_bytes())
    assert run_driver(root, "stage")["status"] == "SU_UNSIGNED"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert not (root / "VORAMNIA" / "VERSIONS" / digest((unsigned / "BOOTX64.EFI").read_bytes())).exists()

    other = package(temp / "other", 13, keys["other"][0], make_pe(13))
    verify_rejected_unchanged(root, other, "SU_BAD_SIGNATURE", initial_active, factory_snapshot)
    bad_hash = package(temp / "bad-hash", 13, keys["owner"][0], make_pe(13))
    data = bytearray((bad_hash / "BOOTX64.EFI").read_bytes()); data[10] ^= 1
    (bad_hash / "BOOTX64.EFI").write_bytes(data)
    verify_rejected_unchanged(root, bad_hash, "SU_BAD_HASH", initial_active, factory_snapshot)
    bad_size = package(temp / "bad-size", 13, keys["owner"][0], make_pe(13))
    (bad_size / "BOOTX64.EFI").write_bytes((bad_size / "BOOTX64.EFI").read_bytes()[:-1])
    verify_rejected_unchanged(root, bad_size, "SU_BAD_SIZE", initial_active, factory_snapshot)
    bad_version = package(temp / "bad-version", 10, keys["owner"][0], make_pe(13))
    verify_rejected_unchanged(root, bad_version, "SU_NOT_NEWER", initial_active, factory_snapshot)
    old_version = package(temp / "old-version", 9, keys["owner"][0], make_pe(13))
    verify_rejected_unchanged(root, old_version, "SU_NOT_NEWER", initial_active, factory_snapshot)
    bad_pe = package(temp / "bad-pe", 13, keys["owner"][0], b"not a PE" * 64, valid_pe=False)
    verify_rejected_unchanged(root, bad_pe, "SU_NOT_PE", initial_active, factory_snapshot)
    bad_manifest = package(temp / "bad-manifest", 13, keys["owner"][0], make_pe(14))
    raw = bytearray((bad_manifest / "manifest.bin").read_bytes()); raw[0] ^= 1
    (bad_manifest / "manifest.bin").write_bytes(raw)
    verify_rejected_unchanged(root, bad_manifest, "SU_INVALID_MANIFEST", initial_active, factory_snapshot)
    no_space = package(temp / "no-space", 13, keys["owner"][0], make_pe(15))
    verify_rejected_unchanged(root, no_space, "SU_NO_SPACE", initial_active, factory_snapshot, free_bytes=100)

    # Valid signed package stages into VERSIONS/<sha> without changing active/factory.
    put_incoming(root, valid)
    valid_payload = (valid / "BOOTX64.EFI").read_bytes()
    valid_sha = digest(valid_payload)
    staged = run_driver(root, "stage")
    assert (staged["status"], staged["version"], staged["factory"]) == ("SU_STAGED", 12, 10)
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    staged_dir = root / "VORAMNIA" / "VERSIONS" / valid_sha
    assert (staged_dir / "BOOTX64.EFI").read_bytes() == valid_payload
    assert (staged_dir / "manifest.bin").read_bytes() == (valid / "manifest.bin").read_bytes()
    assert (staged_dir / "manifest.sig").read_bytes() == (valid / "manifest.sig").read_bytes()
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)

    # Apply requires a staged package; an incoming-only candidate is refused.
    incoming_only = package(temp / "incoming-only", 15, keys["owner"][0], make_pe(16))
    put_incoming(root, incoming_only)
    incoming_only_sha = digest((incoming_only / "BOOTX64.EFI").read_bytes())
    assert run_driver(root, "apply", incoming_only_sha)["status"] == "SU_NOT_STAGED"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)

    # Explicit apply and restore refuse when free space is insufficient.
    assert run_driver(root, "apply", valid_sha, free_bytes=100)["status"] == "SU_NO_SPACE"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "rollback", free_bytes=100)["status"] == "SU_NO_SPACE"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)

    # Explicit apply, host status cross-check, refusal to reapply same version,
    # factory restore, and reapply.
    put_incoming(root, valid)
    assert run_driver(root, "apply", valid_sha)["status"] == "SU_APPLIED"
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert usb.manage(root, "status") == 12
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "apply", valid_sha)["status"] == "SU_NOT_NEWER"
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert run_driver(root, "rollback", free_bytes=100)["status"] == "SU_NO_SPACE"
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "rollback")["status"] == "SU_ROLLED_BACK"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert usb.manage(root, "status") == 10
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "apply", valid_sha)["status"] == "SU_APPLIED"
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert run_driver(root, "rollback")["status"] == "SU_ROLLED_BACK"
    assert (root / usb.BOOT).read_bytes() == initial_active

    # Torn staging leaves active/factory intact and a retry repairs the stage.
    staged_later = package(temp / "torn-stage", 16, keys["owner"][0], make_pe(17))
    later_payload = (staged_later / "BOOTX64.EFI").read_bytes()
    later_sha = digest(later_payload)
    put_incoming(root, staged_later)
    torn = run_driver(root, "stage", tear=f"VORAMNIA/VERSIONS/{later_sha}/BOOTX64.EFI:100")
    assert torn["status"] == "SU_IO_ERROR"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert (root / "VORAMNIA" / "VERSIONS" / later_sha / "BOOTX64.EFI").stat().st_size == 100
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    assert (root / "VORAMNIA" / "VERSIONS" / later_sha / "BOOTX64.EFI").read_bytes() == later_payload

    # Torn activation is recovered by in-Voramnia factory restore and by the
    # existing host rollback path (same Trial 10 recovery layout).
    torn = run_driver(root, "apply", later_sha, tear="EFI/BOOT/BOOTX64.EFI:64")
    assert torn["status"] == "SU_IO_ERROR"
    assert (root / usb.BOOT).stat().st_size == 64
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "rollback")["status"] == "SU_ROLLED_BACK"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert usb.manage(root, "status") == 10
    assert run_driver(root, "apply", later_sha, tear="EFI/BOOT/BOOTX64.EFI:64")["status"] == "SU_IO_ERROR"
    assert usb.manage(root, "rollback") == 10
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)

    # A tampered staged copy is refused before activation.
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    staged_file = root / "VORAMNIA" / "VERSIONS" / later_sha / "BOOTX64.EFI"
    bad = bytearray(staged_file.read_bytes()); bad[10] ^= 1; staged_file.write_bytes(bad)
    assert run_driver(root, "apply", later_sha)["status"] == "SU_BAD_HASH"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)

    # Partial staged copies (missing manifest, missing signature, short payload)
    # are refused before activation and a clean restage repairs the stage.
    partial = package(temp / "partial-stage", 18, keys["owner"][0], make_pe(18))
    partial_payload = (partial / "BOOTX64.EFI").read_bytes()
    partial_sha = digest(partial_payload)
    put_incoming(root, partial)
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    partial_dir = root / "VORAMNIA" / "VERSIONS" / partial_sha
    (partial_dir / "manifest.bin").unlink()
    assert run_driver(root, "apply", partial_sha)["status"] == "SU_NOT_STAGED"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    (partial_dir / "manifest.sig").unlink()
    assert run_driver(root, "apply", partial_sha)["status"] == "SU_UNSIGNED"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    (partial_dir / "BOOTX64.EFI").write_bytes(partial_payload[:100])
    assert run_driver(root, "apply", partial_sha)["status"] == "SU_BAD_SIZE"
    assert (root / usb.BOOT).read_bytes() == initial_active
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "stage")["status"] == "SU_STAGED"
    assert (partial_dir / "BOOTX64.EFI").read_bytes() == partial_payload
    assert run_driver(root, "apply", partial_sha)["status"] == "SU_APPLIED"
    assert (root / usb.BOOT).read_bytes() == partial_payload
    assert_factory_unchanged(root, factory_snapshot)
    assert run_driver(root, "rollback")["status"] == "SU_ROLLED_BACK"
    assert (root / usb.BOOT).read_bytes() == initial_active

print("PASS: signed USB update stages and applies real OpenSSL/VORAUSB1 fixtures; unsigned, bad signature, wrong size/hash/version/PE/manifest, missing-space and partial staged cases are refused; active/factory stay intact; repeated apply, torn stage/apply, partial stage recovery and Trial 10 recovery stay valid.")
