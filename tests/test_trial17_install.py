"""Verify the signed Trial 17 transition and recovery on a disposable clone."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

def main():
    first, second, old, new, source, replica, stable = (Path(p).resolve() for p in sys.argv[1:])
    sys.path.insert(0,str(new))
    import thinkpad_trial14 as updater
    import thinkpad_restore10 as recovery
    import thinkpad_usb as usb
    from trial17_pin import KEY,EFI
    firstkey=first/"TRIAL-14-KEY.DER"
    firstsha=usb.digest(usb.read(first/"14-update"/"BOOTX64.EFI",usb.LIMIT))
    secondkey=second/"TRIAL-15-KEY.DER"
    secondsha=usb.digest(usb.read(second/"15-update"/"BOOTX64.EFI",usb.LIMIT))
    oldkey=old/"TRIAL-16-KEY.DER"
    oldsha=usb.digest(usb.read(old/"16-update"/"BOOTX64.EFI",usb.LIMIT))
    with tempfile.TemporaryDirectory(prefix="vora17-") as td:
        box=Path(td)
        mount=shutil.copytree(replica,box/"usb")
        broken=shutil.copytree(new,box/"broken")
        updater.locate_trial_usb=recovery.locate_trial_usb=lambda:mount
        data=updater.local_firmware(source)
        bits=mount/usb.DATA/updater.DEST
        def no_network(*a,**kw): raise AssertionError("unexpected firmware download")
        def approve(_): return updater.CONFIRM
        assert usb.manage(mount,"status")==13
        def run(kit=new, ask=approve):
            return updater.run(kit,False,None,key_hash=KEY,efi_hash=EFI,
                               prior=16,target=17,ask=ask,tell=lambda _:None,fetch=no_network)
        try: run()
        except ValueError: pass
        else: raise AssertionError("Trial 17 accepted a Trial 13 baseline")
        assert not bits.exists() and usb.manage(mount,"status")==13
        updater.run(first,False,source,key_hash=usb.digest(usb.key(firstkey)),efi_hash=firstsha,
                    ask=approve,tell=lambda _:None,fetch=no_network)
        assert usb.manage(mount,"status")==14 and bits.read_bytes()==data
        try: run()
        except ValueError: pass
        else: raise AssertionError("Trial 17 accepted a signed Trial 14 baseline")
        updater.run(second,False,None,key_hash=usb.digest(usb.key(secondkey)),efi_hash=secondsha,
                    prior=14,target=15,ask=approve,tell=lambda _:None,fetch=no_network)
        assert usb.manage(mount,"status")==15 and bits.read_bytes()==data
        try: run()
        except ValueError: pass
        else: raise AssertionError("Trial 17 accepted a signed Trial 15 baseline")
        updater.run(old,False,None,key_hash=usb.digest(usb.key(oldkey)),efi_hash=oldsha,
                    prior=15,target=16,ask=approve,tell=lambda _:None,fetch=no_network)
        assert usb.manage(mount,"status")==16 and bits.read_bytes()==data
        before=(mount/usb.BOOT).read_bytes()
        assert not run(ask=lambda _:"NO")
        assert (mount/usb.BOOT).read_bytes()==before and bits.read_bytes()==data
        sig=broken/"17-update"/"manifest.sig"
        x=sig.read_bytes();sig.write_bytes(bytes([x[0]^1])+x[1:])
        try: run(broken)
        except (ValueError,subprocess.SubprocessError): pass
        else: raise AssertionError("damaged older signature reached apply")
        assert (mount/usb.BOOT).read_bytes()==before
        bits.write_bytes(data[:-1]+bytes([data[-1]^1]))
        try: run()
        except ValueError: pass
        else: raise AssertionError("changed stored firmware accepted")
        assert (mount/usb.BOOT).read_bytes()==before
        bits.write_bytes(data)
        assert run() and usb.manage(mount,"status")==17 and bits.read_bytes()==data
        assert (mount/usb.BOOT).read_bytes()==(new/"17-update"/"BOOTX64.EFI").read_bytes()
        assert not run()
        (mount/usb.BOOT).write_bytes(b"damaged replica only")
        assert recovery.run(lambda _:recovery.CONFIRM,lambda _:None)
        assert (mount/usb.BOOT).read_bytes()==stable.read_bytes()
    print("PASS: refused old baseline, canceled, bad signature, altered firmware, exact Trial 17 and Trial 10 recovery")

if __name__=="__main__":
    main()
