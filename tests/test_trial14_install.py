"""Exercise the exact signed package against a disposable authenticated USB clone.

Inputs: signed Trial 14 kit, authentic test firmware, saved USB replica with
Trial 13 active, exact known-good Trial 10 EFI. No block devices are opened.
"""
import base64
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

def main():
    kit,firmware,replica,stable = (Path(p).resolve() for p in sys.argv[1:])
    sys.path.insert(0,str(kit))
    import thinkpad_trial14 as t
    import thinkpad_restore10 as recovery
    import thinkpad_usb as usb
    from trial14_pin import KEY,EFI

    data=t.local_firmware(firmware)
    with tempfile.TemporaryDirectory(prefix="vora14-") as wd:
        work=Path(wd)
        mount=shutil.copytree(replica,work/"usb")
        bad=shutil.copytree(kit,work/"bad")
        t.locate_trial_usb=recovery.locate_trial_usb=lambda:mount
        root=mount/usb.DATA
        before=(mount/usb.BOOT).read_bytes()
        assert usb.manage(mount,"status")==13
        assert not (root/t.DEST).exists()
        def ask(x): return "UPDATE"
        def refuse(*x): raise AssertionError("unexpected request or confirmation")
        def tell(x): pass
        def run(package=kit,src=firmware,answer=ask,fetch=refuse):
            return t.run(package,False,src,key_hash=KEY,efi_hash=EFI,ask=answer,tell=tell,fetch=fetch)
        def untouched():
            assert not (root/t.DEST).exists() and (mount/usb.BOOT).read_bytes()==before

        assert not run(answer=lambda _: "CANCEL")
        untouched()
        corrupt=bad/"14-update"/"manifest.sig"
        sig=corrupt.read_bytes()
        corrupt.write_bytes(bytes([sig[0]^1])+sig[1:])
        try: run(bad,answer=refuse)
        except (ValueError,subprocess.SubprocessError): pass
        else: raise AssertionError("corrupt signature unexpectedly accepted")
        untouched()
        tampered=work/"changed.ucode"
        tampered.write_bytes(data[:-1]+bytes([data[-1]^1]))
        try: run(src=tampered)
        except ValueError: pass
        else: raise AssertionError("wrong firmware accepted")
        untouched()

        class Dummy(io.BytesIO):
            def geturl(self): return t.OFFICIAL
        def fetch(url,timeout):
            assert url==t.OFFICIAL and timeout==30
            return Dummy(base64.b64encode(data)+b"\n")
        t.HOSTS=()
        assert run(src=None,fetch=fetch)
        assert t.local_firmware(root/t.DEST)==data
        assert (mount/usb.BOOT).read_bytes()==(kit/"14-update"/"BOOTX64.EFI").read_bytes()
        assert usb.manage(mount,"status")==14
        assert not run(answer=refuse)
        if (mount/"KEEP.TXT").exists():
            assert (mount/"KEEP.TXT").read_bytes()==(replica/"KEEP.TXT").read_bytes()

        (mount/usb.BOOT).write_bytes(b"broken clone")
        assert recovery.run(lambda _:recovery.CONFIRM,tell)
        assert (mount/usb.BOOT).read_bytes()==stable.read_bytes()
        assert (root/t.DEST).read_bytes()==data
    print("PASS: canceled, bad signature, altered firmware, bounded fetch, exact install, rerun and Trial 10 recovery")

if __name__=="__main__":
    main()
