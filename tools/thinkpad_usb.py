#!/usr/bin/env python3
"""Manual, signed Voramnia EFI updates for one dedicated removable USB partition."""
import argparse
import contextlib
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile

MARK = "VORAMNIA-USB-1"
PREFIX = bytes.fromhex("302a300506032b6570032100")  # Ed25519 public key, DER SPKI
HEADER = struct.Struct("<8sII32s")
LIMIT = 2 * 1024 * 1024
TARGET = b"VORAUSB1"
BOOT = Path("EFI/BOOT/BOOTX64.EFI")
DATA = "VORAMNIA"


def command(*args):
    result = subprocess.run(list(map(str, args)), capture_output=True, timeout=20, check=True)
    return result.stdout


def read(path, limit):
    if not stat.S_ISREG(path.lstat().st_mode):
        raise ValueError(f"Not a regular file: {path.name}")
    with path.open("rb") as f:
        result = f.read(limit + 1)
    if len(result) > limit:
        raise ValueError(f"File too large: {path.name}")
    return result


def digest(data):
    return hashlib.sha256(data).hexdigest()


def validate_efi(data):
    if len(data) < 128 or data[:2] != b"MZ":
        raise ValueError("Expected an x86-64 EFI application, not a disk image")
    pe = struct.unpack_from("<I", data, 60)[0]
    if pe + 96 > len(data) or data[pe:pe + 4] != b"PE\0\0" or pe < 64:
        raise ValueError("Invalid PE header")
    if (struct.unpack_from("<H", data, pe + 4)[0] != 0x8664 or
        struct.unpack_from("<H", data, pe + 20)[0] < 70 or
        struct.unpack_from("<H", data, pe + 24)[0] != 0x20B or
        struct.unpack_from("<H", data, pe + 24 + 68)[0] != 10):
        raise ValueError("Expected an x86-64 UEFI application")


def make_manifest(payload, version):
    validate_efi(payload)
    if not 1 <= version <= 0xFFFFFFFF or len(payload) > LIMIT:
        raise ValueError("Invalid trial version or size")
    return HEADER.pack(TARGET, version, len(payload), hashlib.sha256(payload).digest())


def key(path):
    raw = read(path, 44)
    if len(raw) != 44 or not raw.startswith(PREFIX):
        raise ValueError("Expected an Ed25519 public key in DER format")
    return raw


def bundle(folder, trusted):
    signed = read(folder / "manifest.bin", HEADER.size)
    sig = read(folder / "manifest.sig", 64)
    if len(signed) != HEADER.size or len(sig) != 64:
        raise ValueError("Invalid signed manifest or signature length")
    magic, version, size, sha = HEADER.unpack(signed)
    if magic != TARGET or not version or not 0 < size <= LIMIT:
        raise ValueError("Wrong channel, version, or package size")
    # Verify immutable copies of the exact bytes that will be consumed.
    with tempfile.TemporaryDirectory(prefix="vora-usb-verify-") as t:
        t = Path(t)
        for name, data in (("key.der", trusted), ("manifest", signed), ("sig", sig)):
            (t / name).write_bytes(data)
        try:
            command("openssl", "pkeyutl", "-verify", "-pubin", "-keyform", "DER", "-inkey",
                    t / "key.der", "-rawin", "-in", t / "manifest", "-sigfile", t / "sig")
        except subprocess.CalledProcessError as err:
            raise ValueError("Package signature rejected") from err
    payload = read(folder / "BOOTX64.EFI", LIMIT)
    if len(payload) != size or hashlib.sha256(payload).digest() != sha:
        raise ValueError("Signed payload hash or size mismatch")
    validate_efi(payload)
    return version, sha.hex(), payload, signed, sig


def sync_dir(path):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def write_atomically(path, data):
    fd, tmp = tempfile.mkstemp(prefix="VORA-", suffix=".TMP", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
        sync_dir(path.parent)
    finally:
        if os.path.lexists(tmp):
            os.unlink(tmp)


def check_target(supplied):
    """Allow only an explicitly mounted FAT partition on a USB disk, never the host ESP."""
    mount = supplied.absolute()
    if mount.resolve(strict=True) != mount or not mount.is_dir():
        raise ValueError("Select the USB mount directory itself, not an alias")
    if not (mount.is_relative_to("/media") or mount.is_relative_to("/run/media")):
        raise ValueError("Select the mounted USB under /media or /run/media; do not use sudo")
    try:
        info = json.loads(command("findmnt", "--json", "--mountpoint", mount,
                                  "-o", "TARGET,SOURCE,FSTYPE,OPTIONS"))["filesystems"]
    except subprocess.CalledProcessError as err:
        raise ValueError("The supplied directory is not an actual mount") from err
    if (len(info) != 1 or info[0]["target"] != str(mount) or info[0]["fstype"] != "vfat"
            or "rw" not in info[0]["options"].split(",")):
        raise ValueError("Expected the root of a writable FAT-formatted USB partition")
    source = Path(info[0]["source"]).resolve(strict=True)
    if not source.is_relative_to("/dev") or not stat.S_ISBLK(source.stat().st_mode):
        raise ValueError("The mount is not backed by a USB block partition")
    devices = [line.split() for line in command(
        "lsblk", "-n", "-r", "-s", "-o", "TYPE,TRAN", "--", source).decode().splitlines()]
    if [row for row in devices if row and row[0] == "disk"] != [["disk", "usb"]] or not devices or devices[0][:1] != ["part"]:
        raise ValueError("Refusing a non-USB drive or a whole disk")
    return mount


def folder(path):
    if not stat.S_ISDIR(path.lstat().st_mode):
        raise ValueError(f"Expected a direct directory: {path.name}")
    return path


@contextlib.contextmanager
def lock(root):
    # The file descriptor is on the USB itself; two host invocations cannot overlap.
    fd = os.open(root / "HOST.LCK", os.O_CREAT | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
    try:
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise ValueError("Invalid USB lock file")
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as err:
            raise ValueError("Another USB update operation is running") from err
        yield
    finally:
        os.close(fd)


def stage(root, loaded, trusted):
    _, sha, payload, manifest, sig = loaded
    target = folder(root / "VERSIONS") / sha
    if not target.exists():
        temp = Path(tempfile.mkdtemp(prefix="VORA-", dir=target.parent))
        try:
            for name, data in (("BOOTX64.EFI", payload), ("manifest.bin", manifest), ("manifest.sig", sig)):
                write_atomically(temp / name, data)
            os.rename(temp, target)
            sync_dir(target.parent)
        finally:
            if temp.is_dir():
                shutil.rmtree(temp)
    if bundle(folder(target), trusted) != loaded:
        raise ValueError("Stored version does not match the signed package")


def setup(mount, base, public_key, fingerprint):
    trusted = key(public_key)
    if digest(trusted) != fingerprint:
        raise ValueError("USB signing key fingerprint mismatch")
    loaded = bundle(base, trusted)
    # Refuse to take over any existing boot tree or marker, including an incomplete trial.
    if any(os.path.lexists(mount / name) for name in ("EFI", DATA)):
        raise ValueError("Use a dedicated USB without an EFI or VORAMNIA directory")
    root = mount / DATA
    root.mkdir()
    with lock(root):
        (root / "VERSIONS").mkdir()
        stage(root, loaded, trusted)
        write_atomically(root / "KEY.DER", trusted)
        write_atomically(root / "FACTORY.TXT", (MARK + "\n" + loaded[1] + "\n").encode("ascii"))
        (mount / BOOT.parent).mkdir(parents=True)
        sync_dir(mount / "EFI")
        write_atomically(mount / BOOT, loaded[2])
        sync_dir(mount)
    return loaded[0]


def identify(root, sha, trusted):
    if not re.fullmatch(r"[0-9a-f]{64}", sha):
        raise ValueError("Invalid recorded EFI fingerprint")
    loaded = bundle(folder(folder(root / "VERSIONS") / sha), trusted)
    if loaded[1] != sha:
        raise ValueError("Stored package fingerprint mismatch")
    return loaded


def identify_active(root, sha, primary, trial_key):
    # Pins are recorded against a specific payload digest; they never authorize
    # a different incoming package. The active file's SHA determines the lookup.
    pin = folder(root / "VERSIONS") / sha / "PIN.DER"
    for trusted in (primary, trial_key):
        try:
            return identify(root, sha, trusted)
        except ValueError:
            pass
    if os.path.lexists(pin):
        return identify(root, sha, key(pin))
    raise ValueError("Active EFI does not match an authenticated USB version")


def manage(mount, action, candidate=None, new_key=None, fingerprint=None, payload_hash=None, *, expected_active=None):
    root = folder(mount / DATA)
    with lock(root):
        marker = read(root / "FACTORY.TXT", 128).decode("ascii").splitlines()
        if len(marker) != 2 or marker[0] != MARK:
            raise ValueError("Not an initialized Voramnia trial USB")
        trusted = key(root / "KEY.DER")
        factory = identify(root, marker[1], trusted)
        if action == "rollback":
            # Recover the known factory payload, even after an interrupted boot-file replacement.
            if not (mount / "EFI").exists():
                (mount / "EFI").mkdir()
            bootdir = folder(mount / "EFI") / "BOOT"
            bootdir.mkdir(exist_ok=True)
            folder(bootdir)
            sync_dir(bootdir.parent)
            write_atomically(mount / BOOT, factory[2])
            sync_dir(mount)
            return factory[0]

        folder(mount / "EFI")
        folder(mount / BOOT.parent)
        active_sha = digest(read(mount / BOOT, LIMIT))
        owner_key = root / "OWNER.DER"
        issuer = key(owner_key) if os.path.lexists(owner_key) else trusted
        active = identify_active(root, active_sha, issuer, trusted)
        # Recheck under the same lock that will replace the active boot file.
        if expected_active is not None and active[:2] != expected_active:
            raise ValueError("Active EFI is not the exact signed predecessor. No update applied.")
        if action == "status":
            return active[0]
        if action == "enroll":
            if os.path.lexists(owner_key):
                raise ValueError("An ongoing update key is already enrolled")
            future = key(new_key)
            if future == trusted or digest(future) != fingerprint:
                raise ValueError("Use a distinct key and its exact SHA-256 fingerprint")
            write_atomically(owner_key, future)
            return active[0]
        pin_once = action == "apply-pinned"
        if pin_once:
            if os.path.lexists(owner_key):
                raise ValueError("An owner signing key is enrolled; use a package signed by that key")
            issuer = key(new_key)
            if digest(issuer) != fingerprint or not re.fullmatch(r"[0-9a-f]{64}", payload_hash or ""):
                raise ValueError("One-time approval requires exact key fingerprint and EFI SHA-256")
        update = bundle(candidate, issuer)
        if pin_once and update[1] != payload_hash:
            raise ValueError("EFI SHA-256 does not match the one-time approval")
        if update[0] <= active[0]:
            raise ValueError("Not newer than the active trial; use rollback to go back")
        stage(root, update, issuer)
        if pin_once:
            write_atomically(root / "VERSIONS" / update[1] / "PIN.DER", issuer)
        write_atomically(mount / BOOT, update[2])
        return update[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    for name in ("init", "status", "apply", "apply-pinned", "rollback", "enroll", "manifest"):
        p = sub.add_parser(name)
        if name == "manifest":
            p.add_argument("--efi", type=Path, required=True)
            p.add_argument("--version", type=int, required=True)
            p.add_argument("--out", type=Path, required=True)
            continue
        p.add_argument("--usb", type=Path, required=True)
        if name in ("init", "apply", "apply-pinned"):
            p.add_argument("--bundle", type=Path, required=True)
        if name in ("init", "enroll", "apply-pinned"):
            p.add_argument("--public-key", type=Path, required=True)
            p.add_argument("--fingerprint", required=True)
        if name == "apply-pinned":
            p.add_argument("--payload-sha256", required=True)
    args = parser.parse_args()
    try:
        if args.action == "manifest":
            manifest = make_manifest(read(args.efi, LIMIT), args.version)
            with args.out.open("xb") as f:
                f.write(manifest)
            return
        if os.geteuid() == 0:
            raise ValueError("Run this from your normal Pop!_OS account, not as root")
        mount = check_target(args.usb)
        if args.action == "init":
            version = setup(mount, args.bundle, args.public_key, args.fingerprint)
        else:
            version = manage(mount, args.action, getattr(args, "bundle", None),
                             getattr(args, "public_key", None), getattr(args, "fingerprint", None),
                             getattr(args, "payload_sha256", None))
        if args.action == "enroll":
            print("Ongoing owner key enrolled. The original trial remains available for recovery.")
        print(f"Active Voramnia USB trial: {version}. Safely eject the USB before rebooting.")
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as err:
        parser.exit(1, f"Voramnia USB: {err}\n")


if __name__ == "__main__":
    main()
