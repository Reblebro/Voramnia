#!/usr/bin/env python3
"""Drive real QEMU USB HID devices through the firmware-backed desktop."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import time

from thinkpad_usb_gate import Qmp, filehash


def screenshot(qmp, out, name):
    file = out / (name + ".ppm")
    qmp.call("screendump", filename=str(file))
    with file.open("rb") as f:
        if f.readline().strip() != b"P6":
            raise RuntimeError("Unexpected framebuffer encoding")
        w,h = map(int, f.readline().split())
        if f.readline().strip() != b"255":
            raise RuntimeError("Unexpected framebuffer depth")
        pixels = f.read()
    if len(pixels) != w*h*3:
        raise RuntimeError("Partial framebuffer")
    return w,h,pixels


def sample(frame, x, y):
    width, _height, pixels = frame
    i = (y*width+x)*3
    return tuple(pixels[i:i+3])


def crop(frame, x, y, w, h):
    width,_height,pixels = frame
    return b"".join(pixels[(j*width+x)*3:(j*width+x+w)*3] for j in range(y, y+h))


def serial_contains(proc, serial, marker, timeout=25):
    until = time.monotonic()+timeout
    while time.monotonic()<until and proc.poll() is None:
        if serial.exists() and marker in serial.read_bytes():
            return
        time.sleep(.08)
    raise RuntimeError(f"Missing serial marker {marker!r}")


def frame_until(qmp, out, name, predicate):
    for _ in range(35):
        time.sleep(.13)
        frame = screenshot(qmp, out, name)
        if predicate(frame):
            return frame
    raise RuntimeError(f"Expected desktop change did not occur: {name}")


def run(args):
    out = args.out.resolve()
    out.mkdir()
    vars = out/"vars.fd"
    serial = out/"serial.log"
    before = filehash(args.image)
    shutil.copyfile(args.vars, vars)
    cmd = [args.qemu, "-machine","q35,i8042=off","-cpu","max","-m","512","-smp","1",
           "-display","none","-monitor","none","-nic","none","-no-reboot",
           "-drive",f"if=pflash,format=raw,readonly=on,file={args.code.resolve()}",
           "-drive",f"if=pflash,format=raw,file={vars}",
           "-device","qemu-xhci,id=usb","-device","usb-kbd,bus=usb.0","-device","usb-mouse,bus=usb.0",
           "-drive",f"if=none,id=trial,format=raw,readonly=on,file={args.image.resolve()}",
           "-device","usb-storage,bus=usb.0,drive=trial,removable=true,bootindex=1",
           "-serial",f"file:{serial}", "-qmp","stdio"]
    with (out/"qemu.stderr").open("wb") as err:
        with subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=err) as proc:
            try:
                qmp = Qmp(proc)
                if args.explicit:
                    serial_contains(proc,serial,b"ENTER: boot  D: input diagnostics")
                    qmp.key("r")
                serial_contains(proc,serial,b"entering firmware input desktop")
                first=frame_until(qmp,out,"initial",lambda f: sample(f,25,56)==(167,139,250))
                if b"EXIT_BOOT_SERVICES OK" in serial.read_bytes():
                    raise RuntimeError("Firmware desktop policy exited boot services prematurely")
                qmp.key("tab")
                keys=frame_until(qmp,out,"after-tab",lambda f: sample(f,25,150)==(87,197,232))
                assert sample(keys,25,56)!=(167,139,250) and first[:2]==keys[:2]
                (out/"qemu-mice.json").write_text(json.dumps(qmp.call("query-mice"),indent=2)+"\n")
                qmp.call("input-send-event",events=[
                    {"type":"rel","data":{"axis":"x","value":45}},
                    {"type":"rel","data":{"axis":"y","value":20}},
                ])
                w,h=keys[:2]
                moved=frame_until(qmp,out,"usb-pointer",lambda f:
                    crop(f,339,21,66,10)!=crop(keys,339,21,66,10) and
                    crop(f,w//2-4,h//2-4,120,100)!=crop(keys,w//2-4,h//2-4,120,100))
                for _ in range(8):
                    qmp.call("input-send-event",events=[
                        {"type":"rel","data":{"axis":"x","value":127}},
                        {"type":"rel","data":{"axis":"y","value":-127}},
                    ])
                    time.sleep(.04)
                qmp.call("input-send-event",events=[{"type":"btn","data":{"button":"left","down":True}}])
                time.sleep(.15)
                qmp.call("input-send-event",events=[{"type":"btn","data":{"button":"left","down":False}}])
                sx,sy=(w-480)//2,(h-280)//2
                frame_until(qmp,out,"clicked-settings",lambda f: sample(f,sx+2,sy+5)==(27,36,56))
                qmp.key("f5")
                nx,ny=(w-480)//2,(h-300)//2
                blank=frame_until(qmp,out,"notes-open",lambda f: sample(f,nx+2,ny+5)==(27,36,56))
                qmp.key("k")
                frame_until(qmp,out,"notes-typed",lambda f:
                    crop(f,nx+19,ny+65,30,24)!=crop(blank,nx+19,ny+65,30,24))
                qmp.key("apostrophe")
                frame_until(qmp,out,"notes-apostrophe",lambda f:
                    sample(f,nx+36,ny+69)==(229,232,246))
                qmp.call("send-key",keys=[{"type":"qcode","data":"shift"},{"type":"qcode","data":"3"}])
                wrote=frame_until(qmp,out,"notes-symbol",lambda f:
                    sample(f,nx+46,ny+69)==(229,232,246))
                wx,wy=(w-500)//2,(h-264)//2
                panel=lambda f: sample(f,wx+8,wy+8)==(51,43,80)
                badge=lambda f: crop(f,278,10,130,7)
                qmp.key("f4")
                frame_until(qmp,out,"wifi-window-over-notes",lambda f: panel(f) and badge(f)==badge(wrote))
                qmp.key("esc")
                restored=frame_until(qmp,out,"wifi-window-close-restores-notes",lambda f:
                    not panel(f) and sample(f,nx+46,ny+69)==(229,232,246))
                qmp.key("f4")
                frame_until(qmp,out,"wifi-window-repeat",lambda f: panel(f))
                qmp.key("w")
                result=frame_until(qmp,out,"clock-no-card",lambda f: panel(f) and badge(f)!=badge(restored))
                qmp.key("l")
                frame_until(qmp,out,"wifi-qr",lambda f:
                    panel(f) and sample(f,wx+22,wy+62)==(255,255,255) and
                    sample(f,wx+38,wy+78)==(0,0,0))
                qmp.key("esc")
                frame_until(qmp,out,"wifi-qr-back-to-result",lambda f: panel(f) and
                    sample(f,wx+22,wy+62)!=(255,255,255) and badge(f)==badge(result))
                qmp.key("esc")
                frame_until(qmp,out,"wifi-result-close",lambda f: not panel(f) and badge(f)==badge(result))
                qmp.key("f4")
                frame_until(qmp,out,"wifi-result-reopened",lambda f: panel(f) and badge(f)==badge(result))
                qmp.key("esc")
                frame_until(qmp,out,"wifi-result-preserved",lambda f: not panel(f) and badge(f)==badge(result))
                qmp.key("esc")
                frame_until(qmp,out,"notes-closed",lambda f: sample(f,nx+2,ny+5)!=(27,36,56))
                qmp.key("f8")
                time.sleep(.20)
                if b"EXIT_BOOT_SERVICES OK" in serial.read_bytes():
                    raise RuntimeError("F8 left the input workspace without confirmation")
                qmp.key("n")
                serial_contains(proc,serial,b"EXIT_BOOT_SERVICES OK")
                serial_contains(proc,serial,b"INPUT LOOP READY WITHOUT 8042")
                serial_contains(proc,serial,b"INPUT LOOP HEARTBEAT")
                if b"FATAL EXCEPTION" in serial.read_bytes():
                    raise RuntimeError("Native boot failed following the firmware desktop")
            finally:
                proc.terminate()
                try:
                    proc.wait(3)
                except subprocess.TimeoutExpired:
                    proc.kill();proc.wait()
    vars.unlink()
    if before!=filehash(args.image):
        raise RuntimeError("Boot image unexpectedly changed")
    data={"physical_thinkpad":False,"i8042":False,"boot_services_input":True,
          "usb_keyboard_selection_and_notes":True,"notes_apostrophe_and_hash_visible":True,"usb_pointer_motion_and_click":True,
          "wifi_window_open_close_persist_and_no_card":True,"offline_wifi_qr":True,"native_handoff":True,"boot_media_unchanged":True,
          "entry":"explicit R" if args.explicit else "automatic no-8042 fallback"}
    (out/"receipt.json").write_text(json.dumps(data,indent=2)+"\n")
    print("PASS: no-PS/2 USB HID keyboard and click, rendered punctuation, Wi-Fi diagnostics window and clock test without a card, F8+N native boot, unchanged image.")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--qemu",required=True)
    p.add_argument("--explicit",action="store_true",help="Press R instead of waiting for automatic fallback")
    for key in ("code","vars","image","out"):
        p.add_argument("--"+key,type=Path,required=True)
    run(p.parse_args())
