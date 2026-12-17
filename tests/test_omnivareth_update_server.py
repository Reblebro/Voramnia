#!/usr/bin/env python3
"""Loopback test for the Omnivareth local test update server.

Runs the real generator and HTTP server subprocesses, then fetches the signed
package through the compiled C network-update state machine (build/wifi_update_host)
and verifies the staged VORAUSB1 bundle with the repo's own thinkpad_usb.py.
Uses only throwaway test keys and temporary directories.
"""
import concurrent.futures
import hashlib
import os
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
import types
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


def raw_request(port, request):
    with socket.create_connection(("127.0.0.1", port), timeout=10) as sock:
        sock.sendall(request.encode("ascii"))
        chunks = []
        while True:
            chunk = sock.recv(65536)
            if not chunk:
                break
            chunks.append(chunk)
    data = b"".join(chunks)
    head, _, body = data.partition(b"\r\n\r\n")
    line = head.split(b"\r\n", 1)[0].split()
    assert len(line) >= 2 and line[1].isdigit(), data[:200]
    return int(line[1]), head, body


def expect_serve_fails(site_path, needle, host="127.0.0.1", port=0):
    proc = subprocess.Popen([
        sys.executable, str(TOOL), "serve",
        "--site", str(site_path), "--host", host, "--port", str(port),
    ], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        out, err = proc.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        out, err = proc.communicate()
        raise AssertionError(f"serve unexpectedly started; out={out!r} err={err!r}")
    assert proc.returncode != 0, (proc.returncode, out, err)
    assert "UPDATE.URL=" not in out, out
    assert needle.lower() in (out + err).lower(), (needle, out, err)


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
    for path in kit.rglob("*"):
        if path.is_file():
            assert path.suffix != ".pem", path
            assert b"PRIVATE KEY" not in path.read_bytes(), path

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

        # Concurrent requests must all receive the exact immutable package files.
        def fetch_one(name):
            with urllib.request.urlopen(served_url + name, timeout=10) as response:
                return response.status, response.read()
        jobs = ["manifest.bin", "manifest.sig", "BOOTX64.EFI"] * 8
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            fetched = list(pool.map(fetch_one, jobs))
        for name, (status, body) in zip(jobs, fetched):
            assert status == 200, (name, status)
            assert body == (site_dir / name).read_bytes(), name

        # Path traversal, extra paths, URL escaping, query/fragment and
        # absolute-form targets must never serve package or outside bytes.
        bad_targets = [
            "/voramnia/../manifest.bin",
            "/voramnia/./manifest.bin",
            "/../site/voramnia/manifest.bin",
            "/%2e%2e/voramnia/manifest.bin",
            "/voramnia/manifest.bin?x=1",
            "/voramnia/manifest.bin#frag",
            "/voramnia//manifest.bin",
            "/VORAMNIA/manifest.bin",
            "/voramnia/BOOTX64.EFI%20",
            "/voramnia/BOOTX64.EFI%00",
            "/voramnia/extra.txt",
            f"http://127.0.0.1:{port}/voramnia/manifest.bin",
        ]
        for target in bad_targets:
            status, _, body = raw_request(
                port, f"GET {target} HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
            assert status == 404, (target, status, body[:80])
            assert body == b"", (target, body[:80])
        status, _, body = raw_request(
            port, "POST /voramnia/BOOTX64.EFI HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
        assert status == 501, status
        assert update_payload not in body
    finally:
        serve_proc.terminate()
        try:
            serve_proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            serve_proc.kill()
            serve_proc.wait(timeout=5)

    # Adversarial serve inputs: symlink files/directories, missing, oversized,
    # tampered and malformed packages must be rejected before the server starts.
    site_src = kit / "site"

    def clone_site(label):
        dest = temp / ("bad-site-" + label)
        shutil.copytree(site_src, dest)
        return dest

    outside = temp / "outside-secret.bin"
    outside.write_bytes(b"SECRET-OUTSIDE\n")
    bad = clone_site("symlink-file")
    target = bad / "voramnia" / "BOOTX64.EFI"
    target.unlink()
    target.symlink_to(outside)
    expect_serve_fails(bad, "regular")

    bad = temp / "bad-site-symlink-dir"
    bad.mkdir()
    (bad / "voramnia").symlink_to(site_dir, target_is_directory=True)
    expect_serve_fails(bad, "regular")

    bad = temp / "bad-site-link"
    bad.symlink_to(site_src, target_is_directory=True)
    expect_serve_fails(bad, "non-symlink")

    bad = clone_site("missing")
    (bad / "voramnia" / "manifest.sig").unlink()
    expect_serve_fails(bad, "regular directory")

    bad = clone_site("oversize")
    (bad / "voramnia" / "BOOTX64.EFI").write_bytes(b"MZ" + b"\0" * (2 * 1024 * 1024))
    expect_serve_fails(bad, "larger")

    bad = clone_site("manifest-len")
    (bad / "voramnia" / "manifest.bin").write_bytes(b"x" * 47)
    expect_serve_fails(bad, "exactly 48")

    good_manifest = (site_dir / "manifest.bin").read_bytes()
    bad = clone_site("magic")
    (bad / "voramnia" / "manifest.bin").write_bytes(b"BADMAGIC" + good_manifest[8:])
    expect_serve_fails(bad, "magic")

    bad = clone_site("version")
    mutable = bytearray(good_manifest)
    struct.pack_into("<I", mutable, 8, 0)
    (bad / "voramnia" / "manifest.bin").write_bytes(mutable)
    expect_serve_fails(bad, "version")

    bad = clone_site("size")
    mutable = bytearray(good_manifest)
    struct.pack_into("<I", mutable, 12, 1)
    (bad / "voramnia" / "manifest.bin").write_bytes(mutable)
    expect_serve_fails(bad, "size")

    bad = clone_site("hash")
    good_payload = (site_dir / "BOOTX64.EFI").read_bytes()
    tampered = bytearray(good_payload)
    tampered[-1] ^= 1
    (bad / "voramnia" / "BOOTX64.EFI").write_bytes(tampered)
    expect_serve_fails(bad, "SHA-256")

    bad = clone_site("pe")
    not_pe = b"not-an-efi" + b"\0" * 200
    (bad / "voramnia" / "BOOTX64.EFI").write_bytes(not_pe)
    (bad / "voramnia" / "manifest.bin").write_bytes(
        struct.pack("<8sII32s", b"VORAUSB1", UPDATE_VERSION, len(not_pe), hashlib.sha256(not_pe).digest()))
    expect_serve_fails(bad, "x86-64")

    bad = clone_site("sig")
    (bad / "voramnia" / "manifest.sig").write_bytes(b"\0" * 64)
    expect_serve_fails(bad, "all zero")

    expect_serve_fails(site_src, "host", host="bad..host")
    expect_serve_fails(site_src, "port", port=65536)

    # Bad hosts, ports and existing owner paths must fail without creating or
    # modifying anything.
    def generate_cmd(out_path, host="127.0.0.1", port_value=port):
        return [sys.executable, str(TOOL), "generate",
                "--base-layout", str(base), "--payload", str(active_file),
                "--version", str(UPDATE_VERSION), "--host", host,
                "--port", str(port_value), "--out", str(out_path)]

    invalid_hosts = ["bad..host", "-evil", "evil-", "999.999.999.999",
                     "0.0.0.0", "a" * 300, "host name", "http://x",
                     "a" * 63 + "." + "b" * 63 + "." + "c" * 63 + "." + "d" * 57]
    for index, host in enumerate(invalid_hosts):
        out = temp / f"gen-bad-host-{index}"
        result = subprocess.run(generate_cmd(out, host=host), capture_output=True, text=True, timeout=60)
        assert result.returncode != 0, (host, result.stdout, result.stderr)
        assert "error:" in result.stderr.lower(), (host, result.stderr)
        assert "UPDATE.URL=" not in result.stdout, (host, result.stdout)
        assert not out.exists() and not out.is_symlink(), host

    for index, port_value in enumerate((0, 65536, -1)):
        out = temp / f"gen-bad-port-{index}"
        result = subprocess.run(generate_cmd(out, port_value=port_value), capture_output=True, text=True, timeout=60)
        assert result.returncode != 0, (port_value, result.stdout, result.stderr)
        assert "UPDATE.URL=" not in result.stdout, (port_value, result.stdout)
        assert not out.exists() and not out.is_symlink(), port_value

    def tree_snapshot(root):
        return sorted((str(path.relative_to(root)), path.read_bytes())
                      for path in root.rglob("*") if path.is_file())

    owner_dir = temp / "owner-out"
    owner_dir.mkdir()
    (owner_dir / "OWNER.txt").write_text("owner data must survive\n")
    owner_before = tree_snapshot(owner_dir)
    result = subprocess.run(generate_cmd(owner_dir), capture_output=True, text=True, timeout=60)
    assert result.returncode != 0 and "already exists" in result.stderr, (result.stdout, result.stderr)
    assert tree_snapshot(owner_dir) == owner_before

    owner_file = temp / "owner-file"
    owner_file.write_text("owner file must survive\n")
    result = subprocess.run(generate_cmd(owner_file), capture_output=True, text=True, timeout=60)
    assert result.returncode != 0 and "already exists" in result.stderr, (result.stdout, result.stderr)
    assert owner_file.read_text() == "owner file must survive\n"

    owner_target = temp / "owner-target"
    owner_target.mkdir()
    (owner_target / "KEEP.txt").write_text("keep\n")
    target_before = tree_snapshot(owner_target)
    owner_link = temp / "owner-link"
    owner_link.symlink_to(owner_target, target_is_directory=True)
    result = subprocess.run(generate_cmd(owner_link), capture_output=True, text=True, timeout=60)
    assert result.returncode != 0 and "already exists" in result.stderr, (result.stdout, result.stderr)
    assert owner_link.is_symlink() and tree_snapshot(owner_target) == target_before

    broken_target = temp / "owner-broken-target"
    broken_link = temp / "owner-broken-link"
    broken_link.symlink_to(broken_target)
    result = subprocess.run(generate_cmd(broken_link), capture_output=True, text=True, timeout=60)
    assert result.returncode != 0 and "already exists" in result.stderr, (result.stdout, result.stderr)
    assert broken_link.is_symlink() and not broken_target.exists()

    # A failure after private test keys are generated must remove the keys and
    # the partial output kit without touching any existing owner files.
    failed_kit = temp / "failed-kit"
    pems_before = set(path.relative_to(temp) for path in temp.rglob("*.pem"))
    leftover_before = set(pathlib.Path(tempfile.gettempdir()).glob("omnivareth-test-keys-*"))
    original_sign_bundle = server.sign_bundle
    def inject_failure(*args, **kwargs):
        raise RuntimeError("injected signing failure")
    server.sign_bundle = inject_failure
    try:
        try:
            server.cmd_generate(types.SimpleNamespace(
                base_layout=base, payload=active_file, version=UPDATE_VERSION,
                host="127.0.0.1", port=port, out=failed_kit, no_marker=False))
            raise AssertionError("expected injected failure")
        except RuntimeError as exc:
            assert "injected signing failure" in str(exc)
    finally:
        server.sign_bundle = original_sign_bundle
    assert not failed_kit.exists() and not failed_kit.is_symlink()
    assert set(path.relative_to(temp) for path in temp.rglob("*.pem")) == pems_before
    assert set(pathlib.Path(tempfile.gettempdir()).glob("omnivareth-test-keys-*")) == leftover_before

print("PASS: Omnivareth throwaway-key generator and HTTP server stage, apply, restore, and reject symlinks, traversal, bad hosts, owner overwrite and leftover keys")
