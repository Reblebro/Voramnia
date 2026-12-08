# ThinkPad X1 Yoga Gen 3 USB trial

This is the non-installing physical acceptance track for Lilly's hardware
preview. Base: `b768a649d263e590f86bfaabdff867b3fb4e9fa6c960bff87aa725153c45cb73`.
It does not change her VM updater, the review branch, or the on-disk state
schema. Trial 1 boots the hardware profile from that base. Trial 2 adds its
visible USB trial identity and clearer warning that Notes is session-only.
The important milestone is switching a real boot payload on the same USB.

## Deployment and recovery boundaries

- The two EFI payloads have experimental guest disk access disabled.
  The Pop!_OS host tool operates only on the owner's selected, mounted FAT
  partition on a USB drive. It refuses root, whole drives, internal or
  non-USB devices, the system EFI mount, and takeover of any existing EFI
  tree. It never formats, writes raw devices, or changes UEFI variables.
- The adapter verifies an Ed25519-signed, USB-only manifest and the exact
  EFI bytes before switching `EFI/BOOT/BOOTX64.EFI`. It syncs the new file
  and retains the verified factory EFI independently on the same USB.
  Factory rollback is owner-triggered from Pop!_OS. This is not automatic
  boot-failure detection or a guarantee across media/power failure.
- Trial authenticity and firmware Secure Boot are separate. The trial
  EFI files are not signed by a key enrolled in the ThinkPad firmware.
  Leave Secure Boot and firmware policy alone. If the one-time boot menu
  won't launch the USB, go back to Pop!_OS and note the exact screen.
- There is no network or in-OS installer in this hardware profile. The
  Linux helper applies a locally supplied, authenticated release on the
  existing USB without reformatting it. New packages require an ongoing
  signing key chosen by the owner. The starter public key is only for
  the two trial payloads; it is not a shipping or signing-service key.

## Physical gate Lilly should review

1. Boot Pop!_OS normally and choose a dedicated spare UEFI-capable USB.
2. Use F12 at the ThinkPad logo to pick the USB for a one-time boot.
3. Trial 1: confirm the desktop appears; open Settings with F3 and press
   Tab three times for Hardware. Check keyboard, touchpad and display.
   Send the boot screen or exact error, not personal device serials.
4. Restart into Pop!_OS, manually apply Trial 2 to the same USB, eject it,
   and boot with F12. Confirm the title **VORAMNIA USB TRIAL 2**.
5. Restart back into Pop!_OS, run rollback, eject, and verify Trial 1 boots
   again. Internal Pop!_OS should still boot with the USB unplugged.

EFIs and guest disk-write isolation were checked under a virtual xHCI USB
controller and OVMF. That does not establish physical ThinkPad boot,
touchpad support, Wi-Fi, sleep, persistent Notes, or general app support.

## Owner-signed future packages

In a private directory outside the USB, generate or use an owner-held
Ed25519 key. Keep the private key off the USB and out of GitHub and chat.

```sh
openssl genpkey -algorithm ED25519 -out owner-private.pem
openssl pkey -in owner-private.pem -pubout -outform DER -out owner-public.der
sha256sum owner-public.der
python3 tools/thinkpad_usb.py enroll --usb "$USB" \
  --public-key owner-public.der --fingerprint <independently-verified-key-sha256>
```

One explicit owner-key enrollment is allowed after the supplied trial.
The starter key remains valid only for authenticating the factory or
already installed trial payload, not for accepting additional updates.
For a new reviewed EFI, build **without VM storage**, place its file in a
new directory as `BOOTX64.EFI`, use an increasing USB-trial version, and
sign that manifest with the same owner key. Do not reuse Lilly's VM
manifest format or release numbers; the formats intentionally differ.

```sh
mkdir -p update
cp build/EFI/BOOT/BOOTX64.EFI update/
python3 tools/thinkpad_usb.py manifest --version 3 \
  --efi update/BOOTX64.EFI --out update/manifest.bin
openssl pkeyutl -sign -rawin -inkey owner-private.pem \
  -in update/manifest.bin -out update/manifest.sig
python3 tools/thinkpad_usb.py apply --usb "$USB" --bundle update
```

Verify the physical boot and input before relying on it. Until a supported
physical storage driver exists, keep user data on Pop!_OS. The VM track has
its own separately tested Notes persistence across guest versions.
