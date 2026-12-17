#!/usr/bin/env python3
"""Omnivareth-owned local test update server and signed-package generator.

This tool is only for local Lab 43 physical tests. It uses the Python standard
library and the repository's own tools/thinkpad_usb.py signing and verification
code. Every generation creates throwaway Ed25519 test keys in a temporary
directory and deletes them before returning. It never reads or uses real owner
keys. The server uses plain HTTP only and serves exactly manifest.bin,
manifest.sig, and BOOTX64.EFI under /voramnia/.

Typical use on a second computer on the same LAN:
  generate --base-layout USB-LAYOUT/VORAMNIA --payload EFI/BOOT/BOOTX64.EFI \
      --version 12 --host 192.168.1.50 --port 8080 --out /tmp/vora-fetch-kit
  serve --site /tmp/vora-fetch-kit/site --host 192.168.1.50 --port 8080
"""
import argparse
import hashlib
import http.server
import ipaddress
import pathlib
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

TEST_MARKER = b"\nOMNIVARETH LAB 43 LOCAL TEST UPDATE\n"
FACTORY_MAGIC = b"VORAMNIA-USB-1\n"
SITE_PREFIX = "/voramnia/"
SERVED_NAMES = ("manifest.bin", "manifest.sig", "BOOTX64.EFI")
MANIFEST_HEADER = struct.Struct("<8sII32s")
PAYLOAD_LIMIT = 2 * 1024 * 1024
HOST_LABEL_RE = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?")


def fail(message):
    raise SystemExit(f"error: {message}")


def load_signing():
    try:
        import thinkpad_usb as usb
    except ImportError as exc:
        fail(f"cannot import repo signing code tools/thinkpad_usb.py: {exc}")
    return usb


def check_host(host):
    if not host:
        fail("--host must be the chosen IPv4 address or hostname of this device")
    try:
        address = ipaddress.IPv4Address(host)
    except ValueError:
        address = None
        if all(ch.isdigit() or ch == "." for ch in host) or not host or len(host) > 253:
            fail("--host must be a valid IPv4 address or hostname")
        if host.endswith(".") or any(not HOST_LABEL_RE.fullmatch(label)
                                     for label in host.split(".")):
            fail("--host must be a valid IPv4 address or hostname")
    if address is not None and (address.is_unspecified or address.is_multicast):
        fail("--host must be a reachable LAN IPv4 address or hostname")
    if len(f"http://{host}:65535/voramnia/") >= 256:
        fail("--host is too long for the 255-character UPDATE.URL limit")


def make_url(host, port):
    if not isinstance(port, int) or not 0 <= port <= 65535:
        fail("--port must be 0..65535")
    url = f"http://{host}:{port}/voramnia/"
    if len(url) >= 256:
        fail("UPDATE.URL would exceed the 255-character firmware limit")
    return url


def make_key(usb, folder, name):
    private = folder / f"{name}.pem"
    public = folder / f"{name}.der"
    usb.command("openssl", "genpkey", "-algorithm", "ED25519", "-out", private)
    usb.command("openssl", "pkey", "-in", private, "-pubout",
                "-outform", "DER", "-out", public)
    return private, usb.key(public)


def sign_bundle(usb, folder, payload, version, private, public_der):
    folder.mkdir(parents=True, exist_ok=False)
    (folder / "BOOTX64.EFI").write_bytes(payload)
    manifest = usb.make_manifest(payload, version)
    (folder / "manifest.bin").write_bytes(manifest)
    usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")
    loaded = usb.bundle(folder, public_der)
    if loaded[0] != version or loaded[1] != usb.digest(payload):
        fail("internal test bundle verification failed")
    return loaded


def normalize_layout(path):
    if (path / "FACTORY.TXT").is_file():
        return path
    if (path / "VORAMNIA" / "FACTORY.TXT").is_file():
        return path / "VORAMNIA"
    fail("--base-layout must point to a VORAMNIA layout directory")


def read_layout(usb, path):
    base = normalize_layout(path)
    marker = (base / "FACTORY.TXT").read_bytes()
    if len(marker) != 80 or not marker.startswith(FACTORY_MAGIC):
        fail("base layout has an invalid VORAMNIA/FACTORY.TXT")
    factory_sha = marker[len(FACTORY_MAGIC):79].decode("ascii")
    if not re.fullmatch(r"[0-9a-f]{64}", factory_sha):
        fail("base layout has an invalid factory SHA-256")
    factory_key_path = base / "KEY.DER"
    if not factory_key_path.is_file():
        fail("base layout has no VORAMNIA/KEY.DER")
    factory_key = usb.key(factory_key_path)
    owner_key_path = base / "OWNER.DER"
    trusted = usb.key(owner_key_path) if owner_key_path.is_file() else factory_key
    versions = base / "VERSIONS"
    if not versions.is_dir():
        fail("base layout has no VORAMNIA/VERSIONS directory")
    try:
        factory_version, checked_sha, factory_payload, _, _ = usb.bundle(
            versions / factory_sha, factory_key)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        fail(f"base layout factory bundle is invalid: {exc}")
    if checked_sha != factory_sha:
        fail("base layout factory payload hash mismatch")
    active = []
    for folder in sorted(versions.iterdir()):
        if not folder.is_dir() or folder.name == factory_sha:
            continue
        try:
            version, checked_sha, payload, _, _ = usb.bundle(folder, trusted)
        except (OSError, ValueError, subprocess.SubprocessError):
            continue
        if checked_sha == folder.name and version > factory_version:
            active.append((version, checked_sha, payload))
    if len(active) != 1:
        fail(f"base layout must contain exactly one active bundle; found {len(active)}")
    active_version, active_sha, active_payload = active[0]
    return (factory_version, factory_sha, factory_payload,
            active_version, active_sha, active_payload)


def read_payload(usb, path, expected_sha=None):
    try:
        data = path.read_bytes()
        if len(data) > usb.LIMIT:
            fail(f"payload is larger than {usb.LIMIT} bytes")
        usb.validate_efi(data)
    except OSError as exc:
        fail(f"cannot read --payload: {exc}")
    except ValueError as exc:
        fail(f"invalid --payload: {exc}")
    if expected_sha is not None and usb.digest(data) != expected_sha:
        fail("--payload must be the active EFI payload from --base-layout")
    return data


def cmd_generate(args):
    usb = load_signing()
    check_host(args.host)
    if not 1 <= args.port <= 65535:
        fail("generate --port must be 1..65535")
    url = make_url(args.host, args.port)
    (factory_version, factory_sha, factory_payload,
     active_version, active_sha, active_payload) = read_layout(usb, args.base_layout)
    payload = read_payload(usb, args.payload, active_sha)
    if args.version <= active_version:
        fail(f"--version must be greater than active version {active_version}")
    update_payload = payload if args.no_marker else payload + TEST_MARKER
    try:
        usb.validate_efi(update_payload)
        if len(update_payload) > usb.LIMIT:
            fail("generated update payload is too large")
    except ValueError as exc:
        fail(f"invalid generated update payload: {exc}")

    out = args.out
    if out.exists() or out.is_symlink():
        fail(f"--out already exists: {out}")
    created = False
    try:
        out.mkdir(parents=True)
        created = True
        site_root = out / "site"
        site = site_root / "voramnia"
        site_root.mkdir(parents=True)
        layout_root = out / "layout" / "VORAMNIA"
        layout_root.mkdir(parents=True)
        (layout_root / "VERSIONS").mkdir()

        with tempfile.TemporaryDirectory(prefix="omnivareth-test-keys-") as temp_dir:
            temp = pathlib.Path(temp_dir)
            factory_private, factory_der = make_key(usb, temp, "factory")
            owner_private, owner_der = make_key(usb, temp, "owner")
            update = sign_bundle(usb, site, update_payload, args.version,
                                 owner_private, owner_der)
            (layout_root / "KEY.DER").write_bytes(factory_der)
            (layout_root / "OWNER.DER").write_bytes(owner_der)
            marker = (FACTORY_MAGIC + factory_sha.encode("ascii") + b"\n")
            if len(marker) != 80:
                fail("internal factory marker length error")
            (layout_root / "FACTORY.TXT").write_bytes(marker)
            sign_bundle(usb, layout_root / "VERSIONS" / factory_sha,
                        factory_payload, factory_version, factory_private, factory_der)
            sign_bundle(usb, layout_root / "VERSIONS" / active_sha,
                        active_payload, active_version, owner_private, owner_der)
            factory_fp = usb.digest(factory_der)
            owner_fp = usb.digest(owner_der)
        # Verification above also checks the generated layout with the new test keys.
        (out / "UPDATE.URL").write_text(url + "\n", encoding="ascii")
    except BaseException:
        if created:
            shutil.rmtree(out, ignore_errors=True)
        raise
    print(f"UPDATE.URL={url}")
    print(f"Put this exact URL in VORAMNIA/UPDATE.URL: {url}")
    print(f"Layout: {layout_root}")
    print(f"Site: {site_root}")
    print(f"Update version: {update[0]}")
    print(f"Update payload SHA-256: {update[1]}")
    print(f"Throwaway factory test key SHA-256: {factory_fp}")
    print(f"Throwaway owner test key SHA-256: {owner_fp}")
    print("Throwaway private keys were deleted. Do not use these keys for a real update.")


def valid_efi(data):
    if len(data) < 128 or data[:2] != b"MZ":
        return False
    pe = struct.unpack_from("<I", data, 60)[0]
    if pe < 64 or pe + 96 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        return False
    if (struct.unpack_from("<H", data, pe + 4)[0] != 0x8664 or
            struct.unpack_from("<H", data, pe + 20)[0] < 70 or
            struct.unpack_from("<H", data, pe + 24)[0] != 0x20B or
            struct.unpack_from("<H", data, pe + 24 + 68)[0] != 10):
        return False
    return True


def regular_site_file(path, exact=None, maximum=None):
    try:
        st = path.lstat()
    except OSError as exc:
        fail(f"site file {path.name} is missing or unreadable: {exc}")
    if stat.S_ISLNK(st.st_mode) or not stat.S_ISREG(st.st_mode):
        fail(f"site file {path.name} must be a regular non-symlink file")
    if exact is not None and st.st_size != exact:
        fail(f"site file {path.name} must be exactly {exact} bytes")
    if maximum is not None and st.st_size > maximum:
        fail(f"site file {path.name} is larger than {maximum} bytes")
    return st


def read_site_file(path, exact=None, maximum=None):
    st = regular_site_file(path, exact, maximum)
    try:
        data = path.read_bytes()
    except OSError as exc:
        fail(f"cannot read site file {path.name}: {exc}")
    if len(data) != st.st_size:
        fail(f"site file {path.name} changed while reading")
    return data


def find_site(site_arg):
    try:
        st = site_arg.lstat()
    except OSError as exc:
        fail(f"--site is missing or unreadable: {exc}")
    if stat.S_ISLNK(st.st_mode) or not stat.S_ISDIR(st.st_mode):
        fail("--site must be a regular non-symlink directory")
    candidates = (site_arg / "voramnia", site_arg)
    for base in candidates:
        try:
            bst = base.lstat()
        except OSError:
            continue
        if stat.S_ISLNK(bst.st_mode) or not stat.S_ISDIR(bst.st_mode):
            continue
        ok = True
        for name in SERVED_NAMES:
            try:
                fst = (base / name).lstat()
            except OSError:
                ok = False
                break
            if stat.S_ISLNK(fst.st_mode) or not stat.S_ISREG(fst.st_mode):
                ok = False
                break
        if ok:
            return base
    fail(f"--site must be a regular directory containing voramnia/{', '.join(SERVED_NAMES)}")


def load_site(base):
    manifest = read_site_file(base / "manifest.bin", exact=MANIFEST_HEADER.size)
    sig = read_site_file(base / "manifest.sig", exact=64)
    payload = read_site_file(base / "BOOTX64.EFI", maximum=PAYLOAD_LIMIT)
    if not any(sig):
        fail("manifest.sig must not be all zero")
    magic, version, size, sha = MANIFEST_HEADER.unpack(manifest)
    if magic != b"VORAUSB1":
        fail("manifest.bin has an invalid magic value")
    if not version:
        fail("manifest.bin has an invalid version")
    if not 0 < size <= PAYLOAD_LIMIT:
        fail("manifest.bin has an invalid payload size")
    if len(payload) != size:
        fail("BOOTX64.EFI size does not match manifest.bin")
    if hashlib.sha256(payload).digest() != sha:
        fail("BOOTX64.EFI SHA-256 does not match manifest.bin")
    if not valid_efi(payload):
        fail("BOOTX64.EFI must be an x86-64 UEFI application")
    return {SITE_PREFIX + "manifest.bin": manifest,
            SITE_PREFIX + "manifest.sig": sig,
            SITE_PREFIX + "BOOTX64.EFI": payload}


def cmd_serve(args):
    check_host(args.host)
    if not 0 <= args.port <= 65535:
        fail("serve --port must be 0..65535")
    base = find_site(args.site)
    files = load_site(base)
    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *args):
            pass

        def do_GET(self):
            data = self.server.files.get(self.path)
            if data is None:
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.send_header("Connection", "close")
                self.end_headers()
                self.close_connection = True
                return
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            try:
                self.wfile.write(data)
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            self.close_connection = True

    try:
        server = http.server.ThreadingHTTPServer((args.host, args.port), Handler)
    except OSError as exc:
        fail(f"cannot bind {args.host}:{args.port}: {exc}")
    server.daemon_threads = True
    server.files = files
    port = server.server_address[1]
    url = make_url(args.host, port)
    print(f"UPDATE.URL={url}", flush=True)
    print(f"Put this exact URL in VORAMNIA/UPDATE.URL: {url}", flush=True)
    print("Serving manifest.bin, manifest.sig, BOOTX64.EFI over plain HTTP. Press Ctrl-C to stop.", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


def main():
    parser = argparse.ArgumentParser(
        description="Omnivareth local test update server and signed-package generator (throwaway test keys only)")
    sub = parser.add_subparsers(dest="command", required=True)

    gen = sub.add_parser("generate", help="create a signed test package, layout, and URL file")
    gen.add_argument("--base-layout", type=pathlib.Path, required=True,
                     help="candidate USB-LAYOUT/VORAMNIA directory (or its parent)")
    gen.add_argument("--payload", type=pathlib.Path, required=True,
                     help="active fixed EFI; a test marker is appended by default")
    gen.add_argument("--version", type=int, default=12)
    gen.add_argument("--host", required=True, help="LAN address to print in UPDATE.URL")
    gen.add_argument("--port", type=int, default=8080)
    gen.add_argument("--out", type=pathlib.Path, required=True,
                     help="new output kit directory (site/, layout/, UPDATE.URL)")
    gen.add_argument("--no-marker", action="store_true",
                     help="serve the exact payload bytes without the test marker")
    gen.set_defaults(func=cmd_generate)

    srv = sub.add_parser("serve", help="serve a generated site over plain HTTP")
    srv.add_argument("--site", type=pathlib.Path, required=True,
                     help="generated site directory (contains voramnia/)")
    srv.add_argument("--host", required=True, help="LAN address to bind and print")
    srv.add_argument("--port", type=int, default=8080)
    srv.set_defaults(func=cmd_serve)

    args = parser.parse_args()
    try:
        args.func(args)
    except SystemExit:
        raise
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.exit(1, f"error: {exc}\n")


if __name__ == "__main__":
    main()
