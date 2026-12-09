"""Verify signed USB upgrade, precise baseline, and recovery on a disposable clone."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def refuses(call):
    try:
        call()
    except (ValueError, subprocess.SubprocessError):
        return
    raise AssertionError("Invalid USB update was accepted")


def main():
    source, replica, stable, *kits = (Path(p).resolve() for p in sys.argv[1:])
    assert len(kits) == 5  # Trials 14 to 18, in order.
    new = kits[-1]
    sys.path.insert(0, str(new))
    import thinkpad_trial14 as updater
    import thinkpad_restore10 as recovery
    import thinkpad_usb as usb
    from trial18_pin import EFI, KEY, PREVIOUS

    def pin(kit, n):
        key = usb.key(kit / f"TRIAL-{n}-KEY.DER")
        payload = kit / f"{n}-update"
        efi = usb.digest(usb.read(payload / "BOOTX64.EFI", usb.LIMIT))
        assert usb.bundle(payload, key)[:2] == (n, efi)
        return usb.digest(key), efi

    with tempfile.TemporaryDirectory(prefix="vora-usb-") as temp:
        mount = shutil.copytree(replica, Path(temp) / "usb")
        damaged = shutil.copytree(new, Path(temp) / "damaged")
        updater.locate_trial_usb = recovery.locate_trial_usb = lambda: mount
        data = updater.local_firmware(source)
        bits = mount / usb.DATA / updater.DEST
        selected = mount / usb.BOOT

        def no_network(*_, **__):
            raise AssertionError("Unexpected network request")

        def approve(_):
            return updater.CONFIRM

        def run(kit=new, ask=approve, previous=PREVIOUS):
            return updater.run(kit, False, None, key_hash=KEY, efi_hash=EFI, prior=17,
                               target=18, ask=ask, tell=lambda _: None, fetch=no_network,
                               prior_efi_hash=previous)

        assert usb.manage(mount, "status") == 13 and not bits.exists()
        for n, kit in enumerate(kits[:-1], 14):
            before = selected.read_bytes()
            refuses(run)
            assert usb.manage(mount, "status") == n - 1 and selected.read_bytes() == before
            key, efi = pin(kit, n)
            assert updater.run(kit, False, source if n == 14 else None, key_hash=key, efi_hash=efi,
                               prior=n - 1, target=n, ask=approve, tell=lambda _: None, fetch=no_network)
            assert usb.manage(mount, "status") == n and bits.read_bytes() == data

        before = selected.read_bytes()
        assert usb.digest(before) == PREVIOUS
        assert not run(ask=lambda _: "NO") and selected.read_bytes() == before
        refuses(lambda: run(previous="0" * 64))
        refuses(lambda: usb.manage(mount, "apply-pinned", new / "18-update", new / "TRIAL-18-KEY.DER",
                                   KEY, EFI, expected_active=(17, "0" * 64)))
        assert selected.read_bytes() == before
        sig = damaged / "18-update/manifest.sig"
        raw = sig.read_bytes()
        sig.write_bytes(bytes([raw[0] ^ 1]) + raw[1:])
        refuses(lambda: run(damaged))
        assert selected.read_bytes() == before
        bits.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
        refuses(run)
        assert selected.read_bytes() == before
        bits.write_bytes(data)
        assert run() and usb.manage(mount, "status") == 18 and bits.read_bytes() == data
        assert selected.read_bytes() == (new / "18-update/BOOTX64.EFI").read_bytes()
        assert not run()
        selected.write_bytes(b"damaged clone only")
        assert recovery.run(lambda _: recovery.CONFIRM, lambda _: None)
        assert selected.read_bytes() == stable.read_bytes()
    print("PASS: signed 14–18 chain, exact active digest under lock, wrong version/digest, cancel, tamper, and Trial 10 recovery")


if __name__ == "__main__":
    main()
