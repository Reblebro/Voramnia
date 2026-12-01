#!/usr/bin/env python3
"""Run isolated QEMU/OVMF boot with a temporary NVRAM copy and disk overlay."""
import argparse, pathlib, shutil, subprocess, tempfile, time, sys
p=argparse.ArgumentParser();p.add_argument('--image',type=pathlib.Path,default=pathlib.Path('build/voramnia.img'));p.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'));p.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'));p.add_argument('--log',type=pathlib.Path,default=pathlib.Path('build/boot-smoke.log'));p.add_argument('--timeout',type=int,default=90);args=p.parse_args()
q=shutil.which('qemu-system-x86_64')
if not q or not all(x.is_file() for x in (args.image,args.code,args.vars)):
    sys.exit('BLOCKED: QEMU, matching OVMF code/vars, and a built image are required.')
if args.timeout<1:sys.exit('Invalid timeout')
required=[b'VORAMNIA: EXIT_BOOT_SERVICES OK',b'VORAMNIA: IDT READY',b'VORAMNIA: PAGING OWNED',b'VORAMNIA: PAGE WRITE VERIFIED',b'VORAMNIA: DESKTOP READY',b'VORAMNIA: TIMER IRQ VERIFIED']
args.log.parent.mkdir(parents=True,exist_ok=True);args.log.write_bytes(b'')
with tempfile.TemporaryDirectory(prefix='voramnia-vm-') as tmp:
    nvram=pathlib.Path(tmp)/'vars.fd';shutil.copyfile(args.vars,nvram)
    cmd=[q,'-machine','q35','-accel','tcg','-cpu','max','-m','512','-smp','1','-display','none','-monitor','none','-net','none','-no-reboot','-drive',f'if=pflash,format=raw,readonly=on,file={args.code.resolve()}','-drive',f'if=pflash,format=raw,file={nvram}','-drive',f'file={args.image.resolve()},format=raw,if=virtio,snapshot=on','-serial',f'file:{args.log.resolve()}']
    with subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE) as vm:
        try:
            deadline=time.monotonic()+args.timeout
            while time.monotonic()<deadline:
                data=args.log.read_bytes()
                if b'FATAL EXCEPTION' in data or vm.poll() is not None:break
                if all(m in data for m in required):
                    time.sleep(1);data=args.log.read_bytes()
                    if vm.poll() is None and b'FATAL EXCEPTION' not in data:
                        print('PASS: isolated UEFI boot, owned paging, physical page write, desktop, timer interrupt.');sys.exit(0)
                    break
                time.sleep(.2)
            print('FAIL: missing markers:',[m.decode() for m in required if m not in data]);print(data.decode(errors='replace'));sys.exit(1)
        finally:
            if vm.poll() is None:
                vm.terminate()
                try:vm.wait(timeout=5)
                except subprocess.TimeoutExpired:vm.kill();vm.wait()
