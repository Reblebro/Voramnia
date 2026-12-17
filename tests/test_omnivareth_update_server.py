#!/usr/bin/env python3
"""Loopback test for the Omnivareth local test update server.

Runs the real generator and HTTP server subprocesses, then fetches the signed
package through the compiled C network-update state machine (build/wifi_update_host)
and verifies the staged VORAUSB1 bundle with the repo's own thinkpad_usb.py.
Uses only throwaway test keys and temporary directories.
"""
import hashlib
import pathlib
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "omnivareth_update_server.py"
sys.path.insert(0, str(ROOT / "tools"))
import thinkpad_usb as usb
import omnivareth_update_server as server

DRIVER = ROOT / "build" / "wifi_update_host"
SIGNED_DRIVER = ROOT / "build" / "signed_update_host"
ACTIVE_VERSION = 11
UPDATE_VERSION = 12
RESULT = re.compile(
    r"STATUS=(\S+) STAGE=(.*?) SU=(\S+) STAGE_CALLED=(\d+) "
    r"VERSION=(\d+) ACTIVE=(\d+) FACTORY=(\d+) SHA=([0-9a-f]*)")
SIGNED_RESULT = re.compile(r"STATUS=(\S+) VERSION=(\d+) ACTIVE=(\d+) FACTORY=(\d+) SHA=([0-9a-f]*)")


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
    usb.command("openssl", "pkey", "-in", private, "-pubout",
                "-outform", "DER", "-out", public)
    return private, public.read_bytes()


def write_bundle(folder, payload, version, private, public_der):
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    (folder / "BOOTX64.EFI").write_bytes(payload)
    manifest = usb.make_manifest(payload, version)
    (folder / "manifest.bin").write_bytes(manifest)
    usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")
    loaded = usb.bundle(folder, public_der)
    assert (loaded[0], loaded[1], loaded[2]) == (version, digest(payload), payload)
    return loaded


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def read_line(proc, lines, prefix, timeout=10.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        ready, _, _ = select.select([proc.stdout], [], [], 0.2)
        if ready:
            line = proc.stdout.readline()
            if line:
                lines.append(line)
                if line.startswith(prefix):
                    return line.strip().split("=", 1)[1]
        if proc.poll() is not None:
            break
    raise AssertionError(f"server did not print {prefix}; lines={lines!r} stderr={proc.stderr.read()!r}")


def run_driver(root, url):
    result = subprocess.run([str(DRIVER), "--url", url, "--root", str(root)],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    match = RESULT.search(result.stdout)
    assert match, result.stdout
    return {
        "status": match.group(1), "stage": match.group(2), "su": match.group(3),
        "stage_called": int(match.group(4)), "version": int(match.group(5)),
        "active": int(match.group(6)), "factory": int(match.group(7)),
        "sha": match.group(8),
    }


def run_signed(root, *args):
    assert SIGNED_DRIVER.exists(), "build/signed_update_host missing; run make test"
    result = subprocess.run([str(SIGNED_DRIVER), "--root", str(root), *args],
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    match = SIGNED_RESULT.search(result.stdout)
    assert match, result.stdout
    return {"status": match.group(1), "version": int(match.group(2)),
            "active": int(match.group(3)), "factory": int(match.group(4)),
            "sha": match.group(5)}


with tempfile.TemporaryDirectory(prefix="omnivareth-update-server-") as tmp:
    temp = pathlib.Path(tmp)
    keys = temp / "keys"
    keys.mkdir()
    factory_private, factory_der = make_key(keys, "factory")
    owner_private, owner_der = make_key(keys, "owner")

    factory_payload = make_pe(10)
    active_payload = make_pe(11)
    active_file = temp / "active.efi"
    active_file.write_bytes(active_payload)
    factory_sha = digest(factory_payload)
    active_sha = digest(active_payload)

    base = temp / "base" / "VORAMNIA"
    write_bundle(base / "VERSIONS" / factory_sha, factory_payload, 10,
                 factory_private, factory_der)
    write_bundle(base / "VERSIONS" / active_sha, active_payload, ACTIVE_VERSION,
                 owner_private, owner_der)
    (base / "KEY.DER").write_bytes(factory_der)
    (base / "OWNER.DER").write_bytes(owner_der)
    (base / "FACTORY.TXT").write_bytes(b"VORAMNIA-USB-1\n" + factory_sha.encode("ascii") + b"\n")

    port = free_port()
    kit = temp / "kit"
    generate = subprocess.run([
        sys.executable, str(TOOL), "generate",
        "--base-layout", str(base),
        "--payload", str(active_file),
        "--version", str(UPDATE_VERSION),
        "--host", "127.0.0.1",
        "--port", str(port),
        "--out", str(kit),
    ], capture_output=True, text=True, timeout=60)
    assert generate.returncode == 0, (generate.returncode, generate.stdout, generate.stderr)
    expected_url = f"http://127.0.0.1:{port}/voramnia/"
    assert f"UPDATE.URL={expected_url}" in generate.stdout, generate.stdout
    assert expected_url in generate.stdout, generate.stdout
    assert (kit / "UPDATE.URL").read_text(encoding="ascii") == expected_url + "\n"

    # The generated layout must verify with the fresh throwaway keys, and no
    # private key file may remain in the kit.
    layout = kit / "layout" / "VORAMNIA"
    new_factory_der = (layout / "KEY.DER").read_bytes()
    new_owner_der = (layout / "OWNER.DER").read_bytes()
    assert new_owner_der != owner_der and new_factory_der != factory_der
    assert not list(kit.rglob("*.pem"))
    loaded_factory = usb.bundle(layout / "VERSIONS" / factory_sha, new_factory_der)
    loaded_active = usb.bundle(layout / "VERSIONS" / active_sha, new_owner_der)
    site_dir = kit / "site" / "voramnia"
    loaded_update = usb.bundle(site_dir, new_owner_der)
    assert loaded_factory[0] == 10 and loaded_active[0] == ACTIVE_VERSION
    assert loaded_update[0] == UPDATE_VERSION
    update_payload = active_payload + server.TEST_MARKER
    assert loaded_update[1] == digest(update_payload)
    assert loaded_update[2] == update_payload
    assert loaded_update[3] == (site_dir / "manifest.bin").read_bytes()
    assert loaded_update[4] == (site_dir / "manifest.sig").read_bytes()

    # Build a USB root from the generated layout and set UPDATE.URL.
    usb_root = temp / "usb"
    (usb_root / "EFI" / "BOOT").mkdir(parents=True)
    shutil.copyfile(active_file, usb_root / "EFI" / "BOOT" / "BOOTX64.EFI")
    shutil.copytree(layout, usb_root / "VORAMNIA")
    shutil.copyfile(kit / "UPDATE.URL", usb_root / "VORAMNIA" / "UPDATE.URL")

    # Serve from a copy of the site, without the repository signing code or
    # keys, to prove the server uses only the standard library.
    server_dir = temp / "server"
    server_dir.mkdir()
    shutil.copyfile(TOOL, server_dir / "omnivareth_update_server.py")
    shutil.copytree(kit / "site", server_dir / "site")
    serve_proc = subprocess.Popen([
        sys.executable, str(server_dir / "omnivareth_update_server.py"), "serve",
        "--site", str(server_dir / "site"),
        "--host", "127.0.0.1",
        "--port", str(port),
    ], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        serve_lines = []
        served_url = read_line(serve_proc, serve_lines, "UPDATE.URL=")
        assert served_url == expected_url, (served_url, expected_url)
        assert (usb_root / "VORAMNIA" / "UPDATE.URL").read_text(encoding="ascii").strip() == served_url

        # Check the exact three served files and that other paths are absent.
        for name in ("manifest.bin", "manifest.sig", "BOOTX64.EFI"):
            with urllib.request.urlopen(served_url + name, timeout=10) as response:
                assert response.status == 200
                assert response.read() == (kit / "site" / "voramnia" / name).read_bytes()
        try:
            urllib.request.urlopen(served_url + "extra.txt", timeout=10)
            raise AssertionError("unexpected extra route was served")
        except urllib.error.HTTPError as err:
            assert err.code == 404

        result = run_driver(usb_root, served_url)
        assert result["status"] == "WU_STAGED", result
        assert result["su"] == "SU_STAGED" and result["stage_called"] == 1, result
        assert (result["version"], result["active"], result["factory"]) == (UPDATE_VERSION, ACTIVE_VERSION, 10), result
        assert result["sha"] == digest(update_payload), result
        staged = usb_root / "VORAMNIA" / "VERSIONS" / digest(update_payload)
        assert (staged / "BOOTX64.EFI").read_bytes() == update_payload
        assert (staged / "manifest.bin").read_bytes() == (site_dir / "manifest.bin").read_bytes()
        assert (staged / "manifest.sig").read_bytes() == (site_dir / "manifest.sig").read_bytes()
        assert (usb_root / "EFI" / "BOOT" / "BOOTX64.EFI").read_bytes() == active_payload
        assert usb.manage(usb_root, "status") == ACTIVE_VERSION
        applied = run_signed(usb_root, "apply", digest(update_payload))
        assert applied["status"] == "SU_APPLIED", applied
        assert (usb_root / "EFI" / "BOOT" / "BOOTX64.EFI").read_bytes() == update_payload
        assert usb.manage(usb_root, "status") == UPDATE_VERSION
        rolled = run_signed(usb_root, "rollback")
        assert rolled["status"] == "SU_ROLLED_BACK", rolled
        assert (usb_root / "EFI" / "BOOT" / "BOOTX64.EFI").read_bytes() == factory_payload
        assert usb.manage(usb_root, "status") == 10
    finally:
        serve_proc.terminate()
        try:
            serve_proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            serve_proc.kill()
            serve_proc.wait(timeout=5)

print("PASS: Omnivareth throwaway-key generator and HTTP server stage, apply, and restore a package through the real compiled client path")
