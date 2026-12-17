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

## Signed boot-once milestone

The optional `SIGNED_RELAY_LAB=1` variant now goes beyond the inert
download. On the isolated virtual network, it authenticates the exact
signed `VORAUSB1` offer with an embedded one-use lab Ed25519 public key,
rejects a non-newer version, and requires the owner to press U before
requesting the EFI. It requires the offer's exact length and SHA-256
before invoking firmware LoadImage/StartImage. Firmware policy is not
changed; a firmware rejection does not start the candidate.

QEMU verified six cold-boot cases: no approval, manual one-time
activation, damaged EFI, invalid manifest signature, a valid signed
non-newer offer, and unavailable networking. Only manual approval of
the valid newer image reached the separate candidate kernel marker and
a live desktop. The original removable image stayed bit-for-bit
unchanged. It is a boot-once lab only, not persistent installation,
post-boot networking, or a ThinkPad test. It keeps the virtual-only
runtime guard, does not contact GitHub, and does not accept a release
trust key from the network.

Reproduce with `python3 tools/run_signed_relay_lab.py`, specifying
`--qemu`, `--code`, `--vars`, `--monocypher-dir`, and a new `--out`.
Use the source release [Monocypher 4.0.2](https://monocypher.org/download/monocypher-4.0.2.tar.gz)
for Ed25519 verification (archive SHA-256
`38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c`,
upstream BSD-2-Clause or CC0 license). The same pinned source is now
vendored under `third_party/monocypher` for the signed USB update path;
the optional relay lab still accepts `MONOCYPHER_DIR`. The script deletes
its ephemeral signing key; never use a real release key for the fixture.
Current hardware USB Trial 5 builds to the same previously verified EFI hash.

## Intel 8265 firmware preflight

A read-only library identifies the expected network-class PCIe
function and validates the bounds and section structure of API 36
microcode. Tests reject other adapter IDs, ambiguous inventory,
truncation, broken padding, invalid lengths and the wrong API.
The official Linux firmware fixture SHA-256
`1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56`
passed: two firmware cores, 21 supported initial/runtime data spans,
2,432,528 bytes. See the
[firmware source](https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/intel/iwlwifi/iwlwifi-8265-36.ucode)
and the [Intel wire declarations in Linux](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/intel/iwlwifi/fw/file.h).
No firmware is shipped. This parser has no call to start the adapter
or activate DMA, does not authenticate a firmware supplier, and is
not yet linked into the hardware release.

Next acceptance gate: use the ThinkPad's actual Wi-Fi path, verify
the device initialized and associated, then send an authenticated test
report and manually verify a signed candidate, still without writing
the ThinkPad's internal disk. In-OS input and persistent install remain
separate dependencies. Do not offer the VM lab image for hardware use.
