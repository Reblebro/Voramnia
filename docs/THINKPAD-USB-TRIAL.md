# ThinkPad X1 Yoga Gen 3 USB trial

This is the non-installing physical acceptance track for Lilly's hardware
preview. Base: `b768a649d263e590f86bfaabdff867b3fb4e9fa6c960bff87aa725153c45cb73`.
It does not change her VM updater, the review branch, or the on-disk state
schema. Trial 1 boots the hardware profile from that base. Trial 2 adds its
visible USB trial identity and clearer warning that Notes is session-only.
Trial 3 adds a short firmware menu, keyboard diagnostic, and an exit
before starting the Voramnia kernel. It also tells the owner in Settings
where to apply or roll back a USB update. The important milestone is
switching a real boot payload on the same USB.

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
  the starter payloads; it is not a shipping or signing-service key. Trial 3
  does not require enrolling another permanent key: the new helper has
  `apply-pinned`, which requires explicitly supplied SHA-256 fingerprints
  for the one-time signer and the exact EFI. It never grants that signer
  authority over subsequent updates and it cannot override a permanent
  owner signing key.

## Physical gate Lilly should review

1. Boot Pop!_OS normally and choose a dedicated spare UEFI-capable USB.
2. Use F12 at the ThinkPad logo to pick the USB for a one-time boot.
3. On Trial 3, press **D** at the short firmware menu, then a letter.
   Note whether firmware receives the key. The pointer line reports only
   interface presence, not touchpad function. **Enter** continues to
   the desktop; **Esc** returns control to firmware. If you press
   nothing, the menu starts Voramnia automatically.
4. Confirm the desktop title **VORAMNIA USB TRIAL 3**. Test keyboard and
   touchpad separately after the desktop appears. **F3**, then Tab three
   times, opens the kernel's Hardware page. Report whether the firmware
   and desktop tests behaved differently.
5. Restart into Pop!_OS and verify it still boots with the USB unplugged.
   If exercising recovery, mount the trial USB and use `rollback` to
   restore Trial 1. No reinstall or change to the ThinkPad boot order.

The firmware timeout, keyboard test, Enter continuation, and Esc path
were exercised under OVMF. Signed update, cold boot, rollback, and guest
disk-write isolation were tested against one emulated xHCI USB device. That does not establish physical ThinkPad boot,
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
python3 tools/thinkpad_usb.py manifest --version 4 \
  --efi update/BOOTX64.EFI --out update/manifest.bin
openssl pkeyutl -sign -rawin -inkey owner-private.pem \
  -in update/manifest.bin -out update/manifest.sig
python3 tools/thinkpad_usb.py apply --usb "$USB" --bundle update
```

Verify the physical boot and input before relying on it. Until a supported
physical storage driver exists, keep user data on Pop!_OS. The VM track has
its own separately tested Notes persistence across guest versions.

## Trial 4 follow-up: desktop input and boot status

The owner photographed Trial 3's desktop running from USB on a physical
ThinkPad X1 Yoga Gen 3, then reported no working keyboard or pointer in
the desktop. This confirms boot and graphics, not working input. A missed
timer interrupt or unsupported input hardware can produce the same
stationary screen. Neither is established as the physical cause.

Trial 4's hardware profile removes the dependency on the APIC timer for
input and re-opens the PS/2 keyboard port only when firmware advertises
an 8042 controller. The VM timer path is unchanged. The top bar shows
RUN (blink), PS2 YES/NO, KEY WAIT/OK, and MOUSE WAIT/OK. The indicator
does not expose key values or log typed text. It is a local diagnostic
only; the blink is not an accurate wall clock and the polling loop is
for short hardware tests, not normal battery use. USB HID and native
SMBus/I2C touchpad support are not implemented.

An exact copy of the shipped Trial 3 ready image was cold-booted in
QEMU, updated to the pinned Trial 4 package in place, cold-booted again,
and returned to factory Trial 1. Tests separately verified firmware
keyboard and escape, desktop keyboard and relative pointer movement,
and a heartbeat with the emulated 8042 absent. Nothing here confirms
the advertised controller or input behavior on the physical ThinkPad.

Use the matching Trial 4 kit from Pop!_OS and run
`python3 thinkpad_trial4.py`. The guided command needs one authenticated
and mounted Trial 3 USB. It checks the exact package, displays the mounted
target and waits for the owner's confirmation; it then verifies readback.
No raw device, partitioning, reformat, sudo, update network access, or
internal-boot changes are involved. Add `--status` for inspection only.

Next physical gate: F12 USB boot, try D in the firmware menu, then
press Tab and move the pointer on the Trial 4 desktop. Report the three
independent observations: blinking RUN, KEY OK, and MOUSE OK. Restart
into Pop!_OS after the short test. If input remains unrecognized, a
read-only Pop!_OS inventory can identify which controller driver is
actually serving the keyboard and pointer before changing the kernel.

### Phone update boundary

Keep deployment owner-approved. A first companion should support a
read-only heartbeat with build and boot/input milestone fields, plus
an explicitly approved, verified update on the trial USB with the local
factory escape path intact. It should not stream the screen, collect
typed keys, execute arbitrary chat commands, or touch Pop!_OS storage.
Pop!_OS can host an initial companion only while it is running. A live
phone connection during a native Voramnia boot still needs a supported
network driver or a separate connected device.

## Trial 5: take a boot report from the phone

The owner saw Trial 4's RUN light blink on the actual ThinkPad, with PS2
NO, KEY WAIT and MOUSE WAIT. The kernel loop is alive. The current
kernel did not enable its PS/2 driver; the banner alone did not say
whether the ACPI table was valid, or what bus the built-in inputs use.

Trial 5 automatically draws a large diagnostic panel with readable text
and a QR code on every hardware USB boot. A phone photo works even when
the keyboard and touchpad do not respond. The QR is plain text; it does
not contain a destination or transmit anything. It reports:

- RSDP and FADT: whether Voramnia validated the ACPI root pointer and a
  FADT large/recent enough to provide IA-PC boot flags.
- PS2: whether Voramnia allowed the standard 8042 path. PS2=0 with FADT=0
  means unknown, not proof that the hardware lacks the controller.
- EFIKEY: 0 unavailable, 1 interface present and untested, 2 firmware
  keyboard test passed, 3 no test key received. EFI pointer presence is
  separate from actual movement.
- KEY/MOUSE: native keyboard action or pointer motion witnessed in this
  boot. No key values, screen contents, serial numbers, or addresses.
- USB/NET: device classes observed, not driver availability or connectivity.

The standard-library-only `thinkpad_input_report.py` can be run in
Pop!_OS before applying the update. It reads built-in input device bus
and known driver names from sysfs without sudo, without changing the
machine and without uploading. It doesn't report raw input events,
device names/paths, or Bluetooth and external USB devices.

In QEMU an existing Trial 4 volume upgraded to Trial 5 on the same USB
image and restored Trial 1 successfully. The code and screenshot checks
used an independent decoder to validate the panel with/without 8042 plus
the before/after native input results. Decode again using
`python3 tools/verify_thinkpad_report.py <QEMU-evidence-directory>`
with the optional test-only Pillow and zxing-cpp modules. The hardware
build does not include or require those modules.

The in-place signed update still runs in Pop!_OS via the Trial 5 kit
(`python3 thinkpad_trial5.py`) and waits for explicit confirmation.
Neither the panel nor the inventory sends a live log over the network.
Native logging to a paired phone is a later step after identifying and
supporting a network path. Do not remove Pop!_OS or move to installation
on another computer before hardware input, persistent data, and
verified owner-approved update/recovery all work on the ThinkPad.

## Trial 6 input bridge: usable workspace before native drivers

Trial 5's physical report indicated no advertised 8042, input protocols
exposed by EFI, and no usable desktop input. Trial 6 can open the
Voramnia workspace while it can still read firmware input. This is the
Voramnia desktop, not Linux and not a replacement for post-boot drivers.

`make USB_TRIAL=1 FIRMWARE_DESKTOP=1` adds the USB-only option. When a
valid FADT lacks 8042 and firmware exposes the console keyboard, the
firmware desktop is the default on Trial 6. R selects it explicitly;
N at startup or F8 in the firmware desktop takes the native boot path.
The workspace accepts Tab and arrows, clicks, F3 for Settings, F5 for
session-only Notes, and Esc to close a panel.

The bridge uses UEFI relative and absolute pointer protocols when
usable; unclaimed HID boot mice can also be polled through EFI USB I/O.
It will not detach a firmware driver, reset devices, or enable a
guess-based PS/2 port probe. The USB fallback checks ownership and the
boot mouse interface and endpoint descriptors. If it changes the mouse
protocol, it attempts to restore it on exit. Input is used for the
current session, not logged or uploaded. No firmware boot variables,
disk partitions, internal storage, or persistent desktop files are
written by the test.

The top bar shows KEY OK / MOUSE OK only after observed actions, and
whether a firmware Wi-Fi interface or an Intel 8265 PCI function was
found. The separate 8265 register-read signal requires PCI memory
decoding to already be enabled; it never changes that setting or starts
the adapter. These signals do not mean connected. There is still no
on-device Wi-Fi association, upload, signed install, or runtime stream
in Trial 6.

With emulated 8042 disabled, QEMU passed real USB keyboard icon
selection, USB pointer movement and click, typing in Notes, and F8
handoff to the untouched native desktop path. The signed in-place
upgrade and factory rollback use the same virtual USB. The real
ThinkPad firmware keyboard and touchpad behavior still need a hardware
check. The current Pop!_OS installation remains the fallback.

## Trial 7: separate pointer movement from button reports

On the X1 Yoga Gen 3, the owner verified Trial 6 could read the keyboard
in the firmware desktop: Settings changed and F8 reached the Trial 6
boot report. Touchpad/TrackPoint clicks were received, but the cursor
stayed at an edge and clicks only opened Settings. The subsequent native
report still showed both inputs waiting. F8 starts a fresh native
workspace; firmware desktop changes are not persistent. This is not
evidence that native input or Wi-Fi is working.

Trial 7 reads individual EFI relative pointers before the virtual
console, deduplicates identical interfaces, and polls the independent
USB mouse fallback without blocking it behind absolute reports. Absolute
reports with no contact, invalid coordinates, or only a fixed contact
point do not reposition the cursor. Consecutive valid contact positions
can establish an active absolute drag; releasing does not jump to a
stale coordinate. Recent relative input takes priority. The top bar
distinguishes actual on-screen movement from a button event. F8 opens
a warning instead of leaving the firmware desktop; N confirms and Esc
cancels. These changes are before ExitBootServices, not native drivers.

Verification: the host UEFI loop test covers a fixed corner that would
open Settings, independent motion and click, duplicate handles, absolute
contact and release, and the native confirmation/cancel path. QEMU
without an 8042 verifies USB keyboard, pointer, Notes, and explicit
native handoff. The guided signed update is restricted to Trial 6 on a
verified USB volume; neither networking nor internal storage changes
are part of this build. Physical Trial 7 acceptance still requires
separate touchpad and TrackPoint movement/click checks.

## Physical Trial 7 result and Wi-Fi follow-up

On the ThinkPad X1 Yoga Gen 3, the owner confirmed that the keyboard and
pointer work in the firmware desktop. The Wi-Fi badge reads
`8265 WI-FI FOUND` (PCI identity observed, no firmware WLAN protocol
detected, and no successful read-only CSR proof in this run). Do not
interpret that badge as an associated radio or an internet connection.
The OS still boots from the USB and does not have working native input,
network updates, or persistent workspace state.

The owner also reported layered flashing during interaction and a
missing apostrophe in Notes. This follow-up draws completed dirty
regions in an ordinary RAM buffer before copying them to the display.
It stops redrawing the hidden native boot report when opening firmware
panels. The Notes glyph renderer now draws apostrophes; the input path
also normalizes Unicode curly apostrophes to the supported ASCII form.
The framebuffer-equivalence test checks composition with padded stride,
and the no-8042 QEMU test types and visually checks the apostrophe.
No physical flicker re-test has been requested yet.

## Trial 8: on-device Wi-Fi chip startup check

Trial 8 is the same in-place signed USB flow, from active Trial 7 only.
It includes the composition and Notes apostrophe changes. In the
firmware desktop, press F4 then W, and report the exact top-bar 8265
message. The new test verifies register access and clock readiness,
not Wi-Fi or internet. Details and test bounds are in
[ThinkPad Wi-Fi bring-up](THINKPAD-WIFI-8265.md).

## Trial 9: Wi-Fi window and complete printable ASCII in Notes

The owner confirmed the Trial 8 display no longer flashed on the
ThinkPad, but requested a visible F4 window and more Notes characters.
F4 (or clicking the Wi-Fi status) now opens a centered window. It can
open over Notes without deleting text. The owner can run the guarded
clock check by W or button, close with Esc or X, and reopen the result
without repeating the clock access. The window shows distinct firmware,
PCI, and MAC outcomes rather than conflating those with a connection.
It explicitly has no network connection; no credentials, scans, or
source data are collected.

Notes now preserves lowercase and has glyphs for all 95 printable
ASCII characters, including space and commonly used symbols. Common
curly apostrophes/quotes and long dashes enter as their ASCII equivalents.
Notes remains volatile. Pixel tests verify ink for each of the 94
non-space characters. QEMU checks typed apostrophe and hash, F4 over
an open note, the preserved result, and the still-confirmed F8 handoff.
The Trial 8-to-9 signed USB update retains the installed Pop!_OS and
uses the existing verified USB path, not a new disk image.

## Trial 10: QR for the Wi-Fi clock result

From Trial 9, apply the signed in-place Trial 10 package. Open F4
Wi-Fi Diagnostics, press W to run the same guarded clock test, then
press L or click Show Report. The QR is readable offline with a phone;
Esc returns to the result. The report explains which ownership and
network services were observed and retains the no-takeover guard.
No clipboard, wireless connection, public log, or Pop!_OS reboot is
needed to share the result after this USB update is installed.
## Trial 11 recovery chooser

This manual package expects the signed Trial 10 on an existing managed
USB. It replaces only that USB's boot file, with a chooser whose default
is the exact original Trial 10. It does not change the internal drive,
partitions, or firmware boot order. Follow the package's START-HERE for
the opt-in clock test. If the test hangs, power off, then start the USB
again without selecting the test. If the chooser itself fails on a
particular firmware, boot Pop!_OS without the USB, reconnect it,
and run `python3 thinkpad_restore10.py` from the extracted package.
That restores only the authenticated known-good boot file, after you
type the exact confirmation; it is not a general disk-recovery tool.

## Trial 12 native clock candidate

Use `thinkpad_trial12.py` from the extracted kit while the managed USB
reports Trial 11. The two-key choice and exact Trial 10 fallback are
unchanged. The test now runs after EFI boot services exit and shows the
kernel's safety check and clock outcome in its own report screen. It
needs no keyboard after you choose it. It does not connect to Wi-Fi.
After collecting the report, power off and boot the USB normally.

## Trial 13 firmware-transfer readiness

Use `thinkpad_trial13.py` with the managed USB at Trial 12. The
optional T then Y test reads the 8265 PCI and platform DMA protection
state. It does not upload firmware or start Wi-Fi. Share its QR so
the upload path can be selected for the actual ThinkPad. Power off
when it finishes; Trial 10 remains the USB default. No partitions,
permanent boot settings or firmware security settings change.

### Trial 14 signed USB installer

With Trial 13 active on the verified external VORAMNIA drive, extract the
Trial 14 kit in Downloads and run `python3 thinkpad_trial14.py` from Pop!_OS.
The one explicit UPDATE confirmation stages only the pinned Intel firmware
file and signed USB version. This does not write or partition the internal
drive. The firmware stays on the USB as content-verified data so later boots
do not need Pop!_OS to read it. The installer verifies file and boot readback.

F12 boots the USB, then T followed by Y runs the one-time INIT trial. Take a
photo of the final QR screen. Power off afterward and leave keys alone at the
next chooser for exact Trial 10 recovery. If the chooser itself fails,
`python3 thinkpad_restore10.py` restores the verified Trial 10 EFI from
Pop!_OS; it does not need to remove the separate firmware data file.

### Trial 15 signed USB installer

With Trial 14 active, apply the signed upgrade using
`python3 thinkpad_trial15.py` from the extracted kit while the external
VORAMNIA drive is mounted in Pop!_OS. It reuses Trial 14's verified Intel
firmware and touches only the authenticated USB. F12 then T and Y starts the
one-time test. Its photo shows the exact step at which the card responded or
stopped. Power off after the report; the Trial 10 default is unchanged.

### Trial 16 signed USB installer

Run `python3 thinkpad_trial16.py` from its extracted kit in Pop!_OS.
It requires signed Trial 15 active on the existing external USB and
rechecks the existing pinned Intel image before writing the signed bundle.
The internal disk and partitions are not targets. T then Y opts in for
a single boot; the exact Trial 10 desktop remains the default and is
recoverable using the kit's `thinkpad_restore10.py`.

### Trial 17 signed USB installer

Run `python3 thinkpad_trial17.py` from its extracted kit in Pop!_OS. It
installs only over verified Trial 16 on the external Voramnia USB. It does
not change drive partitions or the internal disk. Use F12 to boot the USB
and T then Y to opt in. The same Trial 10 desktop remains the default and
the kit’s `thinkpad_restore10.py` can recover it if the chooser fails.

### Trial 18 signed USB installer

This installer packages the already tested Lab 18 image. The title of the
one-boot diagnostic screen is still “VORAMNIA LAB 18”. The kit is for
fault isolation, not a verified Wi-Fi connection. From its extracted
folder in Pop!_OS, run `python3 thinkpad_trial18.py`. The installer pins
the exact signed Trial 17 boot file and checks it again under the same
lock as replacing the USB boot file. It uses the existing Intel firmware
after verifying its hash. It never changes partitions or the internal
disk. F12 boots the external Voramnia USB; T then Y opts in. The exact
Trial 10 desktop remains the default and can be restored with
`python3 thinkpad_restore10.py` from the kit if the chooser won't load.

## Voramnia Signed USB Update 1

Build id **VORAMNIA USB UPDATE 1** adds the first signed-update installer
that runs inside Voramnia itself, without Pop!_OS. It uses the existing
`VORAUSB1` package (`manifest.bin`, `manifest.sig`, `BOOTX64.EFI`), the
existing `VORAMNIA/KEY.DER`, optional `VORAMNIA/OWNER.DER`, existing
`VORAMNIA/VERSIONS/<sha>/` layout, and the existing `FACTORY.TXT` Trial 10
recovery copy. Do not use Lilly's `VORAVM01` format for this USB path.

Build it with `make USB_TRIAL=1 SIGNED_USB_UPDATE=1 clean all`. It is a
separate build id from the Lab 38 and Lab 39 Wi-Fi candidates and does not
change them. It requires no VM storage and never runs at boot without an
owner key. At the Voramnia boot menu, press **U** to open the update screen.
Place the same signed bundle produced by `thinkpad_usb.py` under
`\VORAMNIA\INCOMING\` on that USB. The trusted key is `OWNER.DER` when
present, otherwise `KEY.DER`; the factory package is verified with
`KEY.DER`. Keep the `INCOMING` bundle in place for **A**; both inspection
and staging read it before activation.

- **S** verifies the incoming package and writes a verified copy under
  `\VORAMNIA\VERSIONS\<sha>\`. It does not touch the active boot file,
  `FACTORY.TXT`, the factory package, or the enrolled keys.
- **A**, then **Y**, applies a staged package to `\EFI\BOOT\BOOTX64.EFI`.
  It re-verifies signature, size, hash, x64 UEFI compatibility, newer
  version, active build identity, factory recovery copy, policy evidence
  and free space first.
- **R**, then **Y**, restores the exact factory Trial 10 payload using the
  same `FACTORY.TXT` and `VERSIONS/<sha>/` recovery contract as
  `thinkpad_usb.py rollback` and `thinkpad_restore10.py`.

The installer refuses unsigned packages, bad signatures, wrong hashes or
sizes, older or equal versions, non-x64/non-UEFI payloads, invalid
manifests, missing keys, invalid factory recovery data, tampered staged
copies and insufficient free space. Inspection is read-only. There is no
automatic download, check or install.

Staging writes payload, signature and manifest in that order and verifies
the readback. A torn staging write leaves the active and factory copies
untouched; repeating **S** repairs the staged copy. The UEFI simple file
system has no portable atomic rename, so a power loss during active boot
file replacement can damage that file. Recovery is owner-triggered: use
**R** from a still-runnable image, or restore the verified Trial 10 EFI
from Pop!_OS with `thinkpad_restore10.py` (or `thinkpad_usb.py rollback`).
This is not automatic boot-failure detection. The network downloader and
the in-kernel post-Wi-Fi UI action are not implemented by this build; the
package must be placed locally and the owner action is at the Voramnia
boot menu.

Offline proof runs with `make test`:
`tests/test_signed_update.c` drives the real core with Ed25519 fixtures,
and `tests/test_signed_update_install.py` builds a disposable USB with the
existing `tools/thinkpad_usb.py` layout and OpenSSL signing, then runs the
compiled updater for valid install, every refusal, torn staging/activation,
factory restore and host rollback. The pinned Monocypher 4.0.2 source is
vendored at `third_party/monocypher` with its license and provenance.
Physical USB writes, boot of the applied payload and real ThinkPad panel
input remain to be checked on hardware.
