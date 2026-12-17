#!/usr/bin/env python3
"""Boot the real Trial 10 or a synthetic hanging test through the offline chooser."""
import argparse
from pathlib import Path
import shutil
import subprocess

from firmware_desktop_gate import screenshot, serial_contains
from thinkpad_usb_gate import Qmp, filehash

MENU = b"VORAMNIA USB RECOVERY MENU"
CONFIRM = b"WIFI TEST CONFIRMATION"
STABLE = b"Voramnia USB Trial 10 - no disk writes"
DESKTOP = b"entering firmware input desktop"
FIXTURE = b"RECOVERY FIXTURE: TEST ENTERED"


def run(qemu, code, vars_, image, out, clock=False, native=False, dma=False, init=False, init_missing=False, init_trace=False, init_phase=False, init_contain=False, init_rx20=False, init_route=False, init_profile=False, init_startup=False, init_deadline=False, init_command=False, init_cal=False, init_runtime=False, init_survey=False, init_route_detail=False, init_fixed_slot=False, init_bridge_irq=False, init_rx_pointers=False, init_continue=False):
    out = out.resolve()
    out.mkdir()
    variables, serial = out/"vars.fd", out/"serial.log"
    before = filehash(image)
    shutil.copyfile(vars_, variables)
    command = [str(qemu), "-machine", "q35,i8042=off", "-accel", "tcg",
               "-cpu", "max", "-m", "512", "-display", "none", "-monitor", "none", "-nic", "none",
               "-drive", f"if=pflash,format=raw,readonly=on,file={code.resolve()}",
               "-drive", f"if=pflash,format=raw,file={variables}",
               "-device", "qemu-xhci,id=usb", "-device", "usb-kbd,bus=usb.0",
               "-device", "usb-mouse,bus=usb.0",
               "-drive", f"if=none,id=usap,format=raw,readonly=on,file={image.resolve()}",
               "-device", "usb-storage,bus=usb.0,drive=usap,removable=true,bootindex=1",
               "-serial", f"file:{serial}", "-qmp", "stdio"]
    if dma or init:
        command += ["-device", "intel-iommu,intremap=off,caching-mode=on"]
    with (out/"qemu.stderr").open("wb") as err:
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err) as proc:
            qmp = Qmp(proc)

            def step(marker, start=0):
                # Existing serial_contains assumes a fresh log. Wait for a
                # new occurrence within this boot, not an earlier match.
                from time import monotonic, sleep
                end = monotonic() + 30
                while monotonic() < end and proc.poll() is None:
                    state = serial.read_bytes()[start:] if serial.exists() else b""
                    if marker in state:
                        return state
                    sleep(.06)
                raise RuntimeError(f"Missing marker from current boot: {marker!r}")

            def reset():
                off = serial.stat().st_size
                qmp.call("system_reset")
                step(MENU, off)
                return off

            try:
                serial_contains(proc, serial, MENU)
                qmp.key("y")  # A stray confirmation on the first screen cannot start anything.
                step(STABLE)
                assert FIXTURE not in step(DESKTOP)
                print("PASS: an unconfirmed boot reached the exact Trial 10 desktop")

                off = reset()
                qmp.key("t")
                step(CONFIRM, off)
                qmp.key("esc")
                step(STABLE, off)
                assert FIXTURE not in step(DESKTOP, off)
                print("PASS: escape at the second prompt returned to Trial 10")

                off = reset()
                qmp.key("t")
                step(CONFIRM, off)
                qmp.key("y")
                marker = FIXTURE
                if clock:
                    marker = b"VORA-WIFI2 T=11 H=00 R=03"
                if native:
                    marker = b"VORA-WIFI3 T=12 P=01 R=00 D=00"
                if dma:
                    marker = b"VORA-DMA1 T=13 P=01 D=04 N=01 B=00"
                if init:
                    marker = (b"VORA-INIT4 T=17 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00" if init_trace
                              else b"VORA-INIT1 T=14 P=01 D=00 L=00 A=00 R=00 C=00")
                    if init_phase:
                        marker = b"VORA-INIT5 T=18 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=00000000"
                    if init_contain:
                        marker = b"VORA-INIT6 T=19 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=000000000"
                    if init_rx20:
                        marker = b"VORA-INIT6 T=20 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=000000000"
                    if init_route:
                        marker = b"VORA-INIT6 T=21 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_profile:
                        marker = b"VORA-INIT6 T=22 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_startup:
                        marker = b"VORA-INIT6 T=24 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_deadline:
                        marker = b"VORA-INIT6 T=25 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_command:
                        marker = b"VORA-INIT6 T=31 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_cal:
                        marker = b"VORA-INIT6 T=32 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_runtime:
                        marker = b"VORA-INIT6 T=33 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_survey:
                        marker = b"VORA-INIT6 T=34 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_route_detail:
                        marker = b"VORA-INIT6 T=35 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_fixed_slot:
                        marker = b"VORA-INIT6 T=36 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_bridge_irq:
                        marker = b"VORA-INIT6 T=37 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_rx_pointers:
                        marker = b"VORA-INIT6 T=38 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    if init_continue:
                        marker = b"VORA-INIT6 T=39 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000"
                    step(b"8265 firmware missing or hash failed on this USB." if init_missing else
                         b"8265 firmware verified from this USB.", off)
                state = step(marker, off)
                assert STABLE not in state and DESKTOP not in state
                if native or dma or init:
                    assert state.index(b"VORAMNIA: EXIT_BOOT_SERVICES OK") < state.index(marker)
                if clock or native or dma or init:
                    from time import sleep
                    from verify_wifi_report import decode
                    sleep(0.5)
                    screenshot(qmp, out, "wifi-clock-qr")
                    assert decode(out/"wifi-clock-qr.ppm")["raw_report"].encode() == marker
                    if init:
                        step(b"VORAMNIA: NO NETWORK OR DISK WRITES", off)
                        print("PASS: native trial checked the USB firmware policy, refused a missing 8265 and displayed the offline report")
                    elif dma:
                        step(b"VORAMNIA: NO DMA OR DEVICE WRITES", off)
                        print("PASS: real emulated VT-d registers checked read-only; decoded Trial 13 QR")
                    else:
                        print("PASS: clock candidate refused a VM without an 8265; decoded its QR")
                else:
                    print("PASS: two separate keystrokes started the simulated hanging test")

                off = reset()
                step(STABLE, off)
                assert FIXTURE not in step(DESKTOP, off)
                print("PASS: reset from the candidate booted Trial 10 with no keys pressed")
            finally:
                proc.terminate()
                proc.wait(timeout=8)
    if filehash(image) != before:
        raise RuntimeError("The isolated USB image changed")
    print("PASS: the USB image was byte-identical after four boot paths")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--qemu", required=True, type=Path)
    p.add_argument("--code", required=True, type=Path)
    p.add_argument("--vars", required=True, type=Path)
    p.add_argument("--image", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--clock", action="store_true",
                   help="Use the real clock test candidate, not the hanging fixture")
    p.add_argument("--native", action="store_true",
                   help="Use the real Trial 12 native candidate instead of the EFI test")
    p.add_argument("--dma", action="store_true",
                   help="Use the Trial 13 DMA preflight with emulated Intel VT-d")
    p.add_argument("--init", action="store_true", help="Verify Trial 14 with the exact firmware on USB")
    p.add_argument("--init-missing", action="store_true", help="Expect Trial 14 to refuse missing or changed firmware")
    p.add_argument("--init-trace", action="store_true", help="Expect the Trial 17 host fault details report")
    p.add_argument("--init-phase", action="store_true", help="Expect Lab 18 phased PCIe fault observations")
    p.add_argument("--init-contain", action="store_true", help="Expect Lab 19 containment report")
    p.add_argument("--init-rx20", action="store_true", help="Expect RX timing and containment lab")
    p.add_argument("--init-route", action="store_true", help="Expect the upstream forwarding lab report")
    p.add_argument("--init-profile", action="store_true", help="Expect the authenticated 8265 profile lab report")
    p.add_argument("--init-startup", action="store_true", help="Expect the scheduler and PCIe startup lab report")
    p.add_argument("--init-deadline", action="store_true", help="Expect the bounded firmware startup lab report")
    p.add_argument("--init-command", action="store_true", help="Expect the guarded command session lab report")
    p.add_argument("--init-cal", action="store_true", help="Expect the opt-in INIT radio calibration report")
    p.add_argument("--init-runtime", action="store_true", help="Expect the one-boot regular firmware report")
    p.add_argument("--init-survey", action="store_true", help="Expect the one-boot passive survey report")
    p.add_argument("--init-route-detail", action="store_true", help="Expect the Lab 35 route detail report")
    p.add_argument("--init-fixed-slot", action="store_true", help="Expect the Lab 36 fixed slot report")
    p.add_argument("--init-bridge-irq", action="store_true", help="Expect the Lab 37 bridge IRQ report")
    p.add_argument("--init-rx-pointers", action="store_true", help="Expect the Lab 38 RX pointer stop report")
    p.add_argument("--init-continue", action="store_true", help="Expect the Lab 39 continuation report")
    a = p.parse_args()
    run(a.qemu, a.code, a.vars, a.image, a.out, a.clock, a.native, a.dma,
        a.init or a.init_missing or a.init_trace or a.init_phase or a.init_contain or a.init_rx20 or a.init_route or a.init_profile or a.init_startup or a.init_deadline or a.init_command or a.init_cal or a.init_runtime or a.init_survey or a.init_route_detail or a.init_fixed_slot or a.init_bridge_irq or a.init_rx_pointers or a.init_continue,
        a.init_missing, a.init_trace, a.init_phase, a.init_contain, a.init_rx20, a.init_route, a.init_profile, a.init_startup, a.init_deadline, a.init_command, a.init_cal, a.init_runtime, a.init_survey, a.init_route_detail, a.init_fixed_slot, a.init_bridge_irq, a.init_rx_pointers, a.init_continue)


if __name__ == "__main__":
    main()
