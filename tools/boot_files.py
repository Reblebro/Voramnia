#!/usr/bin/env python3
"""Cold-boot file witness. Only operates on newly created temporary VM media."""
import importlib.util
from pathlib import Path
import tempfile,struct,zlib,subprocess,time,shutil,sys
ROOT=Path(__file__).resolve().parent.parent
spec=importlib.util.spec_from_file_location("gate",ROOT/"tools/sovereignty_gate.py")
gate=importlib.util.module_from_spec(spec);spec.loader.exec_module(gate)
OUT=Path(sys.argv[1]).resolve();OUT.mkdir(parents=True,exist_ok=True)
def seal(block):
    struct.pack_into("<I",block,508,zlib.crc32(block[:508]))
    return block
def volume_header():
    h=bytearray(512);h[:8]=b"VORAFS01";struct.pack_into("<III",h,8,263,16,4096);return seal(h)
def expected_bank():
    payload=bytearray(130*512)
    payload[0]=1;payload[8:12]=b"DOCS"
    off=4160;payload[off]=2;payload[off+1]=1
    data=b"HELLO VORAMNIA"
    struct.pack_into("<I",payload,off+4,len(data))
    payload[off+8:off+16]=b"TEST.TXT";payload[off+64:off+64+len(data)]=data
    h=bytearray(512);h[:8]=b"VORABK01";struct.pack_into("<QII",h,8,1,zlib.crc32(payload),130)
    return seal(h)+payload
def boot(disk,out,restore):
    out.mkdir(parents=True,exist_ok=True);log=out/"serial.log";log.write_text("")
    with tempfile.TemporaryDirectory(prefix="vora-files-guest-") as td:
        td=Path(td);sock=td/"qmp.sock";nv=td/"vars.fd"
        shutil.copyfile("/usr/share/OVMF/OVMF_VARS_4M.fd",nv)
        cmd=["qemu-system-x86_64","-machine","q35","-accel","tcg","-cpu","max","-m","512","-smp","1","-display","none","-monitor","none","-nic","none","-no-reboot",
        "-qmp",f"unix:{sock},server=on,wait=off","-drive","if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd",
        "-drive",f"if=pflash,format=raw,file={nv}",
        "-drive",f"if=none,id=system,format=raw,readonly=on,file={ROOT/'build/voramnia.img'}",
        "-device","virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1",
        "-drive",f"if=none,id=state,format=raw,cache=directsync,file={disk}",
        "-device","virtio-blk-pci,drive=state,disable-modern=on,vectors=0","-serial",f"file:{log}"]
        with (out/"qemu.stderr").open("wb") as err,subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=err) as vm:
            q=None
            try:
                deadline=time.monotonic()+180;q=gate.QMP(sock,vm,deadline)
                gate.wait(vm,log,deadline,lambda s:all("VORAMNIA: "+v in s for v in ("DESKTOP READY","FILE VOLUME READY","TIMER IRQ VERIFIED")))
                n=0
                def key(k):
                    nonlocal n
                    n+=1;q.key(k)
                    return gate.wait(vm,log,deadline,lambda s:s.count("VORAMNIA: INPUT APPLIED")>=n)
                def expect(s,**kv):
                    for k,v in kv.items():
                        if gate.last_value(s,"FILES "+k.upper())!=v:raise RuntimeError("Unexpected file manager "+k)
                def type_keys(t):
                    for ch in t:key({" ":"spc",".":"dot"}.get(ch,ch))
                expect(key("f12"),open=1,mode=0,count=1 if restore else 0)
                if not restore:
                    expect(key("f10"),mode=2);type_keys("docs");expect(key("ret"),mode=0,count=1)
                expect(key("ret"),parent=1,count=1 if restore else 0)
                if not restore:
                    expect(key("f9"),mode=1);type_keys("test.txt");expect(key("ret"),mode=0,count=1)
                expect(key("ret"),mode=4,length=14 if restore else 0)
                if not restore:
                    type_keys("hello voramnia")
                    expect(key("f2"),status=1,generation=1,length=14)
                q.call("screendump",filename=str(out/"editor.ppm"));gate.pixels(out/"editor.ppm")
                expect(key("esc"),mode=0,count=1)
                q.call("screendump",filename=str(out/"folder.ppm"));gate.pixels(out/"folder.ppm")
                q.call("quit");vm.wait(timeout=10)
            finally:
                if q:q.close()
                if vm.poll() is None:
                    vm.terminate()
                    try:vm.wait(timeout=5)
                    except subprocess.TimeoutExpired:vm.kill();vm.wait()
with tempfile.TemporaryDirectory(prefix="vora-files-volume-") as td:
    disk=Path(td)/"state.img";gate.state_image(disk)
    with disk.open("r+b") as f:
        f.truncate(4096*512);f.seek(2048*512);f.write(volume_header())
    before=disk.read_bytes()
    boot(disk,OUT/"write",False);after=disk.read_bytes()
    at=2049*512;expected=expected_bank()
    if after[at:at+len(expected)]!=expected or after[:at]!=before[:at] or after[at+len(expected):]!=before[at+len(expected):]:
        raise RuntimeError("File volume bytes do not match independent encoding or unrelated sectors changed")
    boot(disk,OUT/"restore",True)
    if disk.read_bytes()!=after:raise RuntimeError("Restore unexpectedly wrote to disk")
print("PASS: real native guest created folder and file, saved exact text, cold boot restored file; unrelated sectors unchanged")
