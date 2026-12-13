#!/usr/bin/env python3
"""Real OVMF firmware desktop test with a disposable writable boot image.
No host block device access, no unrelated disks, no network."""
import shutil,subprocess,time,struct,zlib,tempfile,sys
from pathlib import Path
from firmware_desktop_gate import screenshot,sample,crop,frame_until,serial_contains
from thinkpad_usb_gate import Qmp
out=Path(sys.argv[1]).resolve();out.mkdir(parents=True,exist_ok=True)
source=Path(sys.argv[2]).resolve()
def extract(image,path):
    subprocess.run(["mcopy","-o","-i",str(image)+"@@1048576","::VORA-DAT.BIN",str(path)],check=True)
    return path.read_bytes()
def bank():
    payload=bytearray(130*512);payload[0]=1;payload[8:12]=b"docs"
    off=4160;payload[off]=2;payload[off+1]=1
    data=b"hello voramnia";struct.pack_into("<I",payload,off+4,len(data))
    payload[off+8:off+16]=b"test.txt";payload[off+64:off+64+len(data)]=data
    h=bytearray(512);h[:8]=b"VORABK01";struct.pack_into("<QII",h,8,1,zlib.crc32(payload),130)
    struct.pack_into("<I",h,508,zlib.crc32(h[:508]));return h+payload
def boot(image,folder,restore):
    folder.mkdir();nv=folder/"vars.fd";serial=folder/"serial.log"
    shutil.copyfile("/usr/share/OVMF/OVMF_VARS_4M.fd",nv)
    cmd=["qemu-system-x86_64","-machine","q35,i8042=off","-cpu","max","-m","512","-smp","1",
         "-display","none","-monitor","none","-nic","none","-no-reboot",
         "-drive","if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd",
         "-drive",f"if=pflash,format=raw,file={nv}",
         "-device","qemu-xhci,id=usb","-device","usb-kbd,bus=usb.0","-device","usb-mouse,bus=usb.0",
         "-drive",f"if=none,id=trial,format=raw,cache=directsync,file={image}",
         "-device","usb-storage,bus=usb.0,drive=trial,removable=true,bootindex=1",
         "-serial",f"file:{serial}","-qmp","stdio"]
    with (folder/"stderr").open("wb") as err,subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=err) as vm:
        try:
            q=Qmp(vm)
            serial_contains(vm,serial,b"ENTER: boot  D: input diagnostics")
            q.key("r")
            serial_contains(vm,serial,b"entering firmware input desktop")
            initial=frame_until(q,folder,"desktop",lambda f:sample(f,25,56)==(167,139,250))
            w,h=initial[:2];ww=1000 if w>=1920 else min(w-32,760);hh=min(h-96,540)
            x,y=(w-ww)//2,(h-hh)//2
            def key(k):q.key(k);time.sleep(.16)
            def type_text(s):
                for ch in s:key({" ":"spc",".":"dot"}.get(ch,ch))
            key("f12")
            frame_until(q,folder,"files",lambda f:sample(f,x+2,y)==(128,217,233))
            if not restore:
                key("f10");type_text("docs");key("ret")
            key("ret")
            if not restore:
                key("f9");type_text("test.txt");key("ret")
            key("ret")
            blank=frame_until(q,folder,"editor-open",lambda f:sample(f,x+20,y+85)==(21,27,46))
            if not restore:
                type_text("hello voramnia");key("f2")
                time.sleep(2)
            final=screenshot(q,folder,"editor")
            key("esc");key("esc");key("esc")
            q.call("quit");vm.wait(timeout=10)
            return crop(final,x+24,y+94,84,8)
        finally:
            if vm.poll() is None:
                vm.terminate()
                try:vm.wait(5)
                except subprocess.TimeoutExpired:vm.kill();vm.wait()
with tempfile.TemporaryDirectory(prefix="vora-usb-files-") as tmp:
    image=Path(tmp)/"trial.img";shutil.copyfile(source,image)
    original=extract(image,out/"before.bin")
    pixels=boot(image,out/"write",False)
    after=extract(image,out/"saved.bin")
    expected=bank()
    if after[512:512+len(expected)]!=expected or after[:512]!=original[:512] or after[512+len(expected):]!=original[512+len(expected):]:
        raise RuntimeError("Unexpected persisted file bytes")
    restored=boot(image,out/"restore",True)
    if pixels!=restored or extract(image,out/"restored.bin")!=after:
        raise RuntimeError("Cold reopen differs or modified volume")
print("PASS: real UEFI USB-media write, independent byte verification and cold reboot readback")
