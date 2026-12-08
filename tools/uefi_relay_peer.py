#!/usr/bin/env python3
"""Single-connection fixture for QEMU guestfwd, never an internet listener."""
import json
from pathlib import Path
import re
import sys

REPORT = re.compile(rb"VORA-RELAY-LAB/1\nPHASE=UEFI\nRSDP=([01])\nFADT=([01])\n"
                    rb"PS2=([01])\nEFIKEY=([0-3])\nEFIPTR=([01])\n")


def reply(code, payload):
    sys.stdout.buffer.write(f"HTTP/1.1 {code}\r\nContent-Type: text/plain\r\n"
                            f"Content-Length: {len(payload)}\r\nConnection: close\r\n\r\n"
                            .encode("ascii") + payload)
    sys.stdout.buffer.flush()


def main(out, flavor):
    source = sys.stdin.buffer
    target = source.readline(512).rstrip(b"\r\n").split(b" ")
    headers = {}
    for _ in range(20):
        line = source.readline(512)
        if line == b"\r\n":
            break
        name, sep, value = line.rstrip(b"\r\n").partition(b":")
        if not sep or name.lower() in headers or not line.endswith(b"\r\n"):
            return reply("400 Bad Request", b"invalid fixture request\n")
        headers[name.lower()] = value.strip()
    else:
        return reply("400 Bad Request", b"oversized fixture headers\n")
    if headers.get(b"host") != b"10.0.2.100:18080":
        return reply("421 Misdirected Request", b"wrong fixture host\n")
    if target == [b"POST", b"/v1/report", b"HTTP/1.1"]:
        length = headers.get(b"content-length", b"")
        if not length.isdigit() or len(length) > 3 or int(length) > 112:
            return reply("400 Bad Request", b"invalid fixture size\n")
        body = source.read(int(length))
        match = REPORT.fullmatch(body)
        if match is None:
            return reply("400 Bad Request", b"invalid report\n")
        out.joinpath("report.json").write_text(json.dumps({
            "phase": "UEFI", **dict(zip(("RSDP", "FADT", "PS2", "EFIKEY", "EFIPTR"),
                                        [int(x) for x in match.groups()])),
        }, indent=2) + "\n")
        return reply("200 OK", b"UNEXPECTED-LAB-BODY\n" if flavor == "bad-ack"
                     else b"BOOT-REPORT-RECEIVED\n")
    if target == [b"GET", b"/v1/latest", b"HTTP/1.1"] and out.joinpath("report.json").is_file():
        out.joinpath("latest.read").write_text("candidate #6, untrusted metadata only\n")
        return reply("200 OK", b"LAB-CANDIDATE-6-NOT-INSTALLABLE\n")
    if target == [b"GET", b"/v1/test-file", b"HTTP/1.1"] and out.joinpath("latest.read").is_file():
        out.joinpath("download.read").write_text("inert test fixture requested\n")
        fixture = b"VORA-LAB-TEST-FILE/1\r\n"
        return reply("200 OK", b"X" + fixture[1:] if flavor == "damaged" else fixture)
    return reply("404 Not Found", b"unknown fixture path\n")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
