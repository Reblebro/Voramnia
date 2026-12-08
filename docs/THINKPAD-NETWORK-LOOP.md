# ThinkPad report and update loop

Owner goal: keep the ThinkPad booted into Voramnia, send diagnostic
reports to an owner-private inbox for review, and use the Update control
to fetch and install explicitly approved releases without going back
to Pop!_OS. The owner has Wi-Fi only for the physical test.

## Verified baseline and evidence

Trial 5 booted on the physical ThinkPad. Its valid ACPI FADT did not
advertise 8042. Firmware keyboard and pointer interfaces were exposed
(not proven to deliver events by this photograph), while native input
did not respond. Detecting a network controller does not mean that a
driver initialized it or that a network connection exists.

Lenovo's [platform specification](https://psref.lenovo.com/syspool/Sys/PDF/ThinkPad/ThinkPad_X1_Yoga_3rd_Gen/ThinkPad_X1_Yoga_3rd_Gen_Spec.PDF)
lists an Intel Wireless-AC 8265 as shipped for this model; a replacement
card is possible. The Linux project's [device notes](https://wireless.docs.kernel.org/en/latest/en/users/drivers/iwlwifi/core_release.html)
identify the firmware family for that chip. Neither is evidence that
the current ThinkPad UEFI exposes a wireless driver or that Voramnia
supports that chip. UEFI has optional [Wi-Fi association protocols](https://uefi.org/specs/UEFI/2.11/27_Network_Protocols_VLAN_and_EAP.html);
physical availability needs a separate test.

A QEMU-only milestone exercises the boot-side sequence with no Linux
guest:
1. Voramnia sends a bounded pre-boot report over firmware HTTP; an
   isolated fixture receives and acknowledges its exact schema.
2. Voramnia reads a test update notice. Reading it never downloads a file.
3. Only after U is pressed, Voramnia fetches a small inert file and checks
   it in memory against the exact SHA-256 compiled into the test.
4. No firmware service, failed acknowledgement, a modified download, or
   an absent approval never prevents the desktop from starting. No file
   is installed or staged; the removable USB image is unchanged.

This is not a hardware release. It is opt-in at build time, requires
QEMU TCG in the running guest, and uses a private, restricted virtual
network; do not flash the lab image. The normal Trial 5 USB build
reproduces the shipped EFI hash, with none of the relay code linked.

The transport uses Boot Services before ExitBootServices. It does not
send runtime logs after the desktop starts. The local test uses HTTP,
has no private credentials, and makes no real GitHub request. Its exact
test-file commitment is not a production update-signature verifier.
The QEMU receipt has six cases: connected with no approval, offline,
bad acknowledgement, manual verified download, manual corrupted
download rejected, and network skipped when the TCG guard fails.

Reproduce with `make USB_TRIAL=1 RELAY_LAB=1`, then
`python3 tools/uefi_relay_gate.py --qemu <qemu> --image build/voramnia.img
--code <OVMF_CODE> --vars <OVMF_VARS> --out <new-output-dir>`.

## Next hardware acceptance gate

- Detect the actual Wi-Fi device and what the ThinkPad firmware exposes.
  If functional firmware Wi-Fi is present, a pre-boot services screen
  can be a bridge. If not, build the supported Wi-Fi and input paths;
  do not enable a guess-based PS/2 port probe. Firmware services are not
  the replacement for post-boot drivers.
- First physical proof: from the Voramnia USB, join Wi-Fi with local
  credentials, then receive one acknowledged opt-in diagnostic in an
  authenticated owner-private inbox, with no Pop!_OS boot required for
  the exchange. Keep network identifiers, filenames, keystrokes, secrets,
  screen captures and personal data out of routine reports. Never add a
  broad GitHub write token to a boot image.
- Use GitHub for release publication, separately from diagnostic
  intake. Require authenticated HTTPS, pinned release signing identity,
  exact digest/version validation, deliberate confirmation, and
  a transactional install with an independently usable rollback.
  Test offline boot, retry, wrong signatures, loss of power, and
  recovery on the same USB before any internal-drive installation.
