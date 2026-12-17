#!/usr/bin/env python3
"""Off-device loopback HTTP test for the manual network update path.

The compiled Voramnia fetch state machine talks to a real local HTTP server
through a small TCP bridge. Packages are real VORAUSB1 fixtures built with
tools/thinkpad_usb.py and verified by the compiled signed_update_stage path.
No hardware, no external network, and no owner data are touched.
"""
import hashlib
import http.server
import pathlib
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import thinkpad_usb as usb

DRIVER = ROOT / "build" / "wifi_update_host"
SIGNED_DRIVER = ROOT / "build" / "signed_update_host"
RESULT = re.compile(
    r"STATUS=(\S+) STAGE=(.*?) SU=(\S+) STAGE_CALLED=(\d+) "
    r"VERSION=(\d+) ACTIVE=(\d+) FACTORY=(\d+) SHA=([0-9a-f]*)"
)
SIGNED_RESULT = re.compile(r"STATUS=(\S+) VERSION=(\d+) ACTIVE=(\d+) FACTORY=(\d+) SHA=([0-9a-f]*)")
LIMIT = 2 * 1024 * 1024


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


def package(folder, version, private, payload):
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    (folder / "BOOTX64.EFI").write_bytes(payload)
    manifest = usb.make_manifest(payload, version)
    (folder / "manifest.bin").write_bytes(manifest)
    usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")
    return folder


def resign(folder, private, version, size, payload):
    manifest = usb.HEADER.pack(usb.TARGET, version, size, hashlib.sha256(payload).digest())
    (folder / "manifest.bin").write_bytes(manifest)
    usb.command("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", private,
                "-in", folder / "manifest.bin", "-out", folder / "manifest.sig")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.requests.append(self.path)
        route = self.server.routes.get(self.path)
        if route is None:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            return
        kind = route["kind"]
        if kind == "redirect":
            self.send_response(302)
            self.send_header("Location", route["location"])
            self.send_header("Content-Length", "0")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            return
        if kind == "hang":
            time.sleep(1.0)
            self.close_connection = True
            return
        data = route["data"]
        if kind == "truncate":
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            try:
                self.wfile.write(data[:max(1, len(data) // 2)])
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            self.close_connection = True
            return
        if kind == "slow":
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            try:
                for off in range(0, len(data), 80):
                    self.wfile.write(data[off:off + 80])
                    self.wfile.flush()
                    if off + 80 < len(data):
                        time.sleep(0.01)
            except (BrokenPipeError, ConnectionResetError):
                pass
            self.close_connection = True
            return
        if kind == "interrupt_once":
            count = self.server.counts.get(self.path, 0) + 1
            self.server.counts[self.path] = count
            if count == 1:
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Connection", "close")
                self.end_headers()
                half = len(data) // 2
                try:
                    self.wfile.write(data[:half])
                    self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError):
                    pass
                self.close_connection = True
                return
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Connection", "close")
        self.end_headers()
        try:
            self.wfile.write(data)
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass
        self.close_connection = True


def serve_package(server, folder, *, manifest=None, sig=None, payload=None,
                  payload_kind="file", manifest_kind="file", sig_kind="file",
                  redirect_location=None):
    routes = {}
    if manifest is None and manifest_kind in ("file", "slow", "truncate"):
        manifest = (folder / "manifest.bin").read_bytes()
    if sig is None and sig_kind in ("file", "slow", "truncate"):
        sig = (folder / "manifest.sig").read_bytes()
    if payload is None and payload_kind in ("file", "interrupt_once", "slow", "truncate"):
        payload = (folder / "BOOTX64.EFI").read_bytes()
    if manifest_kind == "redirect":
        routes["/voramnia/manifest.bin"] = {"kind": "redirect", "location": redirect_location}
    elif manifest_kind == "hang":
        routes["/voramnia/manifest.bin"] = {"kind": "hang"}
    elif manifest is not None:
        routes["/voramnia/manifest.bin"] = {
            "kind": manifest_kind if manifest_kind in ("slow", "truncate") else "file",
            "data": manifest}
    if sig is not None:
        routes["/voramnia/manifest.sig"] = {
            "kind": sig_kind if sig_kind in ("slow", "truncate") else "file",
            "data": sig}
    if payload is not None:
        routes["/voramnia/BOOTX64.EFI"] = {"kind": payload_kind, "data": payload}
    server.routes = routes
    server.requests.clear()
    server.counts.clear()


def run_driver(root, url, tear=None, free_bytes=None):
    cmd = [str(DRIVER), "--url", url, "--root", str(root)]
    if tear:
        cmd += ["--tear", tear]
    if free_bytes is not None:
        cmd += ["--free-bytes", str(free_bytes)]
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (cmd, result.returncode, result.stdout, result.stderr)
    match = RESULT.search(result.stdout)
    assert match, result.stdout
    return {
        "status": match.group(1), "stage": match.group(2), "su": match.group(3),
        "stage_called": int(match.group(4)), "version": int(match.group(5)),
        "active": int(match.group(6)), "factory": int(match.group(7)),
        "sha": match.group(8), "text": result.stdout.splitlines()[-1],
    }


def run_signed(root, *args, tear=None):
    assert SIGNED_DRIVER.exists(), "build/signed_update_host missing; run make test"
    cmd = [str(SIGNED_DRIVER), "--root", str(root)]
    if tear:
        cmd += ["--tear", tear]
    cmd += list(args)
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
    assert result.returncode == 0, (cmd, result.returncode, result.stdout, result.stderr)
    match = SIGNED_RESULT.search(result.stdout)
    assert match, result.stdout
    return {"status": match.group(1), "version": int(match.group(2)),
            "active": int(match.group(3)), "factory": int(match.group(4)),
            "sha": match.group(5)}


def staged(root, sha):
    return root / "VORAMNIA" / "VERSIONS" / sha


def assert_active_factory(root, active_before, marker_before):
    assert (root / usb.BOOT).read_bytes() == active_before
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before


with tempfile.TemporaryDirectory(prefix="vora-wifi-update-") as tmp:
    temp = pathlib.Path(tmp)
    keys = {name: make_key(temp, name) for name in ("factory", "owner", "other")}
    template = temp / "template"
    template.mkdir()
    factory_payload = make_pe(10)
    factory_bundle = package(temp / "factory", 10, keys["factory"][0], factory_payload)
    usb.setup(template, factory_bundle, keys["factory"][1], keys["factory"][2])
    usb.manage(template, "enroll", new_key=keys["owner"][1], fingerprint=keys["owner"][2])
    active_before = (template / usb.BOOT).read_bytes()
    marker_before = (template / "VORAMNIA" / "FACTORY.TXT").read_bytes()
    factory_sha = marker_before.splitlines()[1].decode("ascii")

    valid_payload = make_pe(12)
    valid = package(temp / "valid", 12, keys["owner"][0], valid_payload)
    valid_sha = digest(valid_payload)

    bad_sig_payload = make_pe(13)
    bad_sig = package(temp / "bad-sig", 13, keys["other"][0], bad_sig_payload)
    bad_sig_sha = digest(bad_sig_payload)

    bad_hash_payload = make_pe(14)
    bad_hash = package(temp / "bad-hash", 14, keys["owner"][0], bad_hash_payload)
    tampered = bytearray(bad_hash_payload)
    tampered[244] ^= 0x5a
    (bad_hash / "BOOTX64.EFI").write_bytes(bytes(tampered))
    bad_hash_sha = digest(bytes(tampered))

    wrong_version_payload = make_pe(20)
    wrong_version = package(temp / "wrong-version", 10, keys["owner"][0], wrong_version_payload)
    wrong_version_sha = digest(wrong_version_payload)

    wrong_size_payload = make_pe(15)
    wrong_size = package(temp / "wrong-size", 15, keys["owner"][0], wrong_size_payload)
    resign(wrong_size, keys["owner"][0], 15, len(wrong_size_payload) + 1, wrong_size_payload)
    wrong_size_sha = digest(wrong_size_payload)

    unsigned_payload = make_pe(16)
    unsigned = package(temp / "unsigned", 16, keys["owner"][0], unsigned_payload)
    unsigned_sha = digest(unsigned_payload)

    bad_pe_payload = b"not a PE" * 40
    bad_pe = package(temp / "bad-pe", 17, keys["owner"][0], make_pe(17))
    (bad_pe / "BOOTX64.EFI").write_bytes(bad_pe_payload)
    resign(bad_pe, keys["owner"][0], 17, len(bad_pe_payload), bad_pe_payload)
    bad_pe_sha = digest(bad_pe_payload)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    server.routes = {}
    server.requests = []
    server.counts = {}
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    port = server.server_address[1]
    base = f"http://127.0.0.1:{port}/voramnia/"

    def fresh(name):
        root = temp / ("case-" + name)
        shutil.copytree(template, root)
        return root

    # Valid package stages through the existing verifier.
    root = fresh("valid")
    serve_package(server, valid)
    result = run_driver(root, base)
    assert result["status"] == "WU_STAGED", result
    assert result["su"] == "SU_STAGED" and result["stage_called"] == 1, result
    assert (result["version"], result["active"], result["factory"]) == (12, 10, 10), result
    assert result["sha"] == valid_sha, result
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert (staged(root, valid_sha) / "manifest.bin").read_bytes() == (valid / "manifest.bin").read_bytes()
    assert (staged(root, valid_sha) / "manifest.sig").read_bytes() == (valid / "manifest.sig").read_bytes()
    assert (root / usb.BOOT).read_bytes() == active_before
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    assert server.requests == ["/voramnia/manifest.bin", "/voramnia/manifest.sig", "/voramnia/BOOTX64.EFI"], server.requests

    # Explicit owner apply installs the fetched package; factory stays intact.
    applied = run_signed(root, "apply", valid_sha)
    assert applied["status"] == "SU_APPLIED", applied
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    assert (root / "VORAMNIA" / "VERSIONS" / factory_sha / "BOOTX64.EFI").exists()
    assert usb.manage(root, "status") == 12
    # A repeated apply is refused without touching the active or factory copy.
    reapply = run_signed(root, "apply", valid_sha)
    assert reapply["status"] == "SU_NOT_NEWER", reapply
    assert (root / usb.BOOT).read_bytes() == valid_payload
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    # Explicit owner rollback restores the factory Trial 10 boot file.
    rolled = run_signed(root, "rollback")
    assert rolled["status"] == "SU_ROLLED_BACK", rolled
    assert (root / usb.BOOT).read_bytes() == active_before
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    assert usb.manage(root, "status") == 10

    # Interrupted persistent stage is recovered by a retry, then applied.
    root = fresh("torn-stage")
    serve_package(server, valid)
    torn = run_driver(root, base, tear=f"VORAMNIA/VERSIONS/{valid_sha}/BOOTX64.EFI:100")
    assert torn["status"] == "WU_STORE_ERROR", torn
    assert torn["su"] == "SU_IO_ERROR", torn
    assert (root / usb.BOOT).read_bytes() == active_before
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    assert (staged(root, valid_sha) / "BOOTX64.EFI").stat().st_size == 100
    serve_package(server, valid)
    retry = run_driver(root, base)
    assert retry["status"] == "WU_STAGED", retry
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert (root / usb.BOOT).read_bytes() == active_before
    assert (root / "VORAMNIA" / "FACTORY.TXT").read_bytes() == marker_before
    assert run_signed(root, "apply", valid_sha)["status"] == "SU_APPLIED"
    assert (root / usb.BOOT).read_bytes() == valid_payload

    # USB full during fetch persistence is refused without staging.
    root = fresh("no-space")
    serve_package(server, valid)
    result = run_driver(root, base, free_bytes=100)
    assert result["status"] == "WU_STORE_ERROR", result
    assert result["su"] == "SU_NO_SPACE" and result["stage_called"] == 1, result
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    serve_package(server, valid)
    recovered = run_driver(root, base)
    assert recovered["status"] == "WU_STAGED", recovered
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert_active_factory(root, active_before, marker_before)

    # Write error while persisting incoming files is refused; retry recovers.
    root = fresh("incoming-write-error")
    serve_package(server, valid)
    result = run_driver(root, base, tear="VORAMNIA/INCOMING/BOOTX64.EFI:100")
    assert result["status"] == "WU_STORE_ERROR", result
    assert result["su"] == "SU_IO_ERROR" and result["stage_called"] == 1, result
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    serve_package(server, valid)
    result = run_driver(root, base)
    assert result["status"] == "WU_STAGED", result
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert_active_factory(root, active_before, marker_before)

    # Repeated manual fetch keeps the same staged package and leaves active/factory intact.
    root = fresh("repeat-fetch")
    serve_package(server, valid)
    first = run_driver(root, base)
    assert first["status"] == "WU_STAGED", first
    assert server.requests == ["/voramnia/manifest.bin", "/voramnia/manifest.sig", "/voramnia/BOOTX64.EFI"], server.requests
    serve_package(server, valid)
    second = run_driver(root, base)
    assert second["status"] == "WU_STAGED", second
    assert server.requests == ["/voramnia/manifest.bin", "/voramnia/manifest.sig", "/voramnia/BOOTX64.EFI"], server.requests
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert_active_factory(root, active_before, marker_before)

    # A refused fetch followed by a valid fetch recovers without silent fallback.
    root = fresh("repeat-after-fail")
    serve_package(server, wrong_version)
    refused = run_driver(root, base)
    assert refused["status"] == "WU_VERIFY_REFUSED", refused
    assert not staged(root, wrong_version_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    serve_package(server, valid)
    accepted = run_driver(root, base)
    assert accepted["status"] == "WU_STAGED", accepted
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert_active_factory(root, active_before, marker_before)

    # Slow response completes when each chunk arrives within the timeout.
    root = fresh("slow")
    serve_package(server, valid, payload_kind="slow")
    result = run_driver(root, base)
    assert result["status"] == "WU_STAGED", result
    assert result["su"] == "SU_STAGED" and result["stage_called"] == 1, result
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload
    assert_active_factory(root, active_before, marker_before)

    # Persistent truncated stream in manifest or signature is refused safely.
    root = fresh("truncate-manifest-stream")
    serve_package(server, valid, manifest_kind="truncate")
    result = run_driver(root, base)
    assert result["status"] == "WU_BAD_RESPONSE", result
    assert "UPDATE HTTP RESPONSE INVALID" in result["text"], result
    assert result["stage_called"] == 0, result
    assert server.requests.count("/voramnia/manifest.bin") >= 2, server.requests
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    root = fresh("truncate-signature-stream")
    serve_package(server, valid, sig_kind="truncate")
    result = run_driver(root, base)
    assert result["status"] == "WU_BAD_RESPONSE", result
    assert result["stage_called"] == 0, result
    assert server.requests.count("/voramnia/manifest.sig") >= 2, server.requests
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Well-formed but truncated manifest or signature bodies are refused.
    root = fresh("short-manifest")
    serve_package(server, valid, manifest=(valid / "manifest.bin").read_bytes()[:20])
    result = run_driver(root, base)
    assert result["status"] == "WU_BAD_RESPONSE", result
    assert result["stage_called"] == 0, result
    assert server.requests == ["/voramnia/manifest.bin"], server.requests
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    root = fresh("short-signature")
    serve_package(server, valid, sig=(valid / "manifest.sig").read_bytes()[:32])
    result = run_driver(root, base)
    assert result["status"] == "WU_BAD_RESPONSE", result
    assert result["stage_called"] == 0, result
    assert server.requests == ["/voramnia/manifest.bin", "/voramnia/manifest.sig"], server.requests
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Zero signature is refused; a validly signed wrong PE header is refused.
    root = fresh("zero-signature")
    serve_package(server, valid, sig=bytes(64))
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_BAD_SIGNATURE" and result["stage_called"] == 1, result
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)
    root = fresh("wrong-pe")
    serve_package(server, bad_pe)
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_NOT_PE" and result["stage_called"] == 1, result
    assert not staged(root, bad_pe_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Connection refused is reported as a TCP failure after bounded retries.
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    probe.bind(("127.0.0.1", 0))
    refused_port = probe.getsockname()[1]
    probe.close()
    root = fresh("refused")
    result = run_driver(root, f"http://127.0.0.1:{refused_port}/voramnia/")
    assert result["status"] == "WU_TCP_FAILED", result
    assert "UPDATE TCP FAILED" in result["text"], result
    assert result["stage_called"] == 0, result
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Bad signature is refused by the existing verifier.
    root = fresh("bad-sig")
    serve_package(server, bad_sig)
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_BAD_SIGNATURE" and result["stage_called"] == 1, result
    assert not staged(root, bad_sig_sha).exists()
    assert (root / usb.BOOT).read_bytes() == active_before
    assert run_signed(root, "apply", bad_sig_sha)["status"] == "SU_NOT_STAGED"
    assert (root / usb.BOOT).read_bytes() == active_before

    # Bad payload hash is refused.
    root = fresh("bad-hash")
    serve_package(server, bad_hash)
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_BAD_HASH" and result["stage_called"] == 1, result
    assert not staged(root, bad_hash_sha).exists()
    assert run_signed(root, "apply", bad_hash_sha)["status"] == "SU_NOT_STAGED"
    assert (root / usb.BOOT).read_bytes() == active_before

    # Wrong version (not newer than active) is refused.
    root = fresh("wrong-version")
    serve_package(server, wrong_version)
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_NOT_NEWER" and result["stage_called"] == 1, result
    assert not staged(root, wrong_version_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Wrong manifest size is refused.
    root = fresh("wrong-size")
    serve_package(server, wrong_size)
    result = run_driver(root, base)
    assert result["status"] == "WU_VERIFY_REFUSED", result
    assert result["su"] == "SU_BAD_SIZE" and result["stage_called"] == 1, result
    assert not staged(root, wrong_size_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Unsigned package (missing signature) is refused before staging.
    root = fresh("unsigned")
    serve_package(server, unsigned, sig=None)
    server.routes.pop("/voramnia/manifest.sig", None)
    result = run_driver(root, base)
    assert result["status"] == "WU_HTTP_ERROR", result
    assert result["stage_called"] == 0, result
    assert not staged(root, unsigned_sha).exists()

    # Oversized payload is refused from Content-Length before download.
    root = fresh("too-large")
    serve_package(server, valid, payload=b"\0" * (LIMIT + 1))
    result = run_driver(root, base)
    assert result["status"] == "WU_TOO_LARGE", result
    assert result["stage_called"] == 0, result

    # Redirect to an unexpected host is refused and never followed.
    root = fresh("redirect")
    serve_package(server, valid, manifest_kind="redirect",
                  redirect_location="http://198.51.100.1/evil/")
    result = run_driver(root, base)
    assert result["status"] == "WU_REDIRECT_REFUSED", result
    assert result["stage_called"] == 0, result
    assert server.requests == ["/voramnia/manifest.bin"], server.requests

    # No response times out and is refused.
    root = fresh("timeout")
    serve_package(server, valid, manifest_kind="hang")
    result = run_driver(root, base)
    assert result["status"] == "WU_TIMEOUT", result
    assert "UPDATE FETCH TIMED OUT" in result["text"], result
    assert result["stage_called"] == 0, result
    assert not staged(root, valid_sha).exists()
    assert_active_factory(root, active_before, marker_before)

    # Interrupted payload transfer retries and recovers.
    root = fresh("interrupt")
    serve_package(server, valid, payload_kind="interrupt_once")
    result = run_driver(root, base)
    assert result["status"] == "WU_STAGED", result
    assert result["su"] == "SU_STAGED" and result["stage_called"] == 1, result
    assert server.counts.get("/voramnia/BOOTX64.EFI") == 2, server.counts
    assert (staged(root, valid_sha) / "BOOTX64.EFI").read_bytes() == valid_payload

    # HTTPS is refused explicitly; no TLS stack is linked.
    root = fresh("https")
    server.requests.clear()
    result = run_driver(root, f"https://127.0.0.1:{port}/voramnia/")
    assert result["status"] == "WU_HTTPS_UNSUPPORTED", result
    assert result["stage_called"] == 0, result
    assert server.requests == [], server.requests

    # Bad URL is refused.
    root = fresh("bad-url")
    result = run_driver(root, base + "?x=1")
    assert result["status"] == "WU_BAD_URL", result
    assert result["stage_called"] == 0, result

    server.shutdown()
    server.server_close()

print("PASS: loopback HTTP fetch persists valid package, applies on explicit owner action, restores factory Trial 10, refuses refused/timeout/slow/truncated/bad signature/hash/PE/size/version/zero-signature/USB-full/write-error/staged-refusal cases, and recovers interrupted fetch, repeated fetch and torn stage")
