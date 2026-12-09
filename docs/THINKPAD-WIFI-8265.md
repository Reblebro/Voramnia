# ThinkPad Wi-Fi: 8265 bring-up

## Physical baseline

Trial 7 on the ThinkPad X1 Yoga Gen 3 reports `8265 WI-FI FOUND`.
That is a matching PCI configuration-space ID and network class, not
BAR access, device firmware, scan results, or a network connection.
Voramnia found neither of the UEFI WLAN protocols from its current
boot path. Build the native path first; do not depend on Ethernet,
changing firmware settings, or replacing Voramnia with Linux.

## Verified off-device

`iwl8265_upload.c` builds an ordered, testable transfer plan for Intel's
API-36 firmware. It pins an exact SHA-256 and size, uses the two CPU
section groups in each image, and keeps paged spans out of the initial
DMA channel. It limits buffer lengths and addresses to the documented
service descriptor and splits transfers at changes in SRAM window mode.
A transfer needs its current completion ticket before the plan advances.
Errors stop the sequence; a timeout is not permission to reuse DMA memory.
It also recognizes the two legacy shapes of the initial ALIVE reply,
without exposing raw pointers or marking the radio online.

Tests run against the exact Intel blob from linux-firmware, not a mock
blob alone. At 128 KiB per chunk, the initialization phase covers eleven
chunks with 676,972 resident bytes, and the runtime phase covers ten
chunks with 636,520 resident bytes. At 4 KiB they cover 169 and 158
chunks, respectively. A one-byte firmware mutation is rejected. RX
fixtures cover malformed headers, invalid lengths, truncation, failed
firmware, and radio blocking. No real PCI configuration, DMA, RF, or
network traffic is performed by this change, and no Intel blob is
redistributed here.

## Next end-to-end gates

1. One dedicated controller: validate the BAR and ownership, take it out
   of its inactive state, and establish bounded register reads. Keep the
   installed OS and the USB boot path recoverable throughout.
2. Map DMA correctly with a bounded lifetime, bring up the command and
   RX rings, stage the initialization image, and require a real ALIVE
   message on the actual ThinkPad. Stop and unwind on missing ALIVE or
   if the device is not in a known state. A mock acknowledgement is
   never sufficient for a hardware gate.
3. Establish board NVM and regulatory data, load runtime and paging,
   then prove a scan. Association and WPA authentication are separate.
   Enter credentials locally in Voramnia, not in chats or logs.
4. Prove IP and HTTPS on Wi-Fi, then check and apply signed updates only
   on a local owner action. Keep a known-good boot path and test rollback
   on the same USB before considering an internal install. Diagnostics
   remain local unless a private receiver is purposefully configured.

Primary references:
- [Intel driver firmware release matrix](https://wireless.docs.kernel.org/en/latest/en/users/drivers/iwlwifi/core_release.html)
- [API-36 firmware in linux-firmware](https://gitlab.com/kernel-firmware/linux-firmware/-/raw/main/intel/iwlwifi/iwlwifi-8265-36.ucode)
- [Legacy Flow Handler definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-fh.h)
- [PCIe firmware service channel sequencing](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c)
- [Firmware ALIVE wire layouts](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/alive.h)

## Trial 8: verify physical register access and the chip clock

In the firmware desktop, F4 opens a prompt. W explicitly runs a
single diagnostic; Esc does nothing to the controller. The ordinary
boot-time badge remains read-only and the diagnostic never runs
automatically. The code requires exactly one matching PCI function,
declines an already bound driver or bus mastering, temporarily claims
PCI I/O without an exclusive open, checks the assigned memory BAR, and
enables only memory decoding when necessary. It checks CSR access.
On a sleeping legacy NIC it sets INIT_DONE and waits up to 25 ms for
the MAC clock, then clears only its own request and restores PCI state.
It does not set bus mastering, reset the PCI function, load radio
firmware, read any passwords, or send or receive network traffic. The
display distinguishes an unbound BAR, a register failure, a timeout, a
ready clock, and a cleanup failure. A cleanup failure requires reboot
before attempting another diagnostic or switching to the native test.

A signed Trial 7-to-8 update was verified on a replica USB with
cancellation, digest readback, and factory rollback; QEMU with no
Wi-Fi card exercised both the F4 cancel and confirmed no-card paths,
in addition to the prior keyboard, pointer and rendered apostrophe
checks. Mock PCI tests cover active and sleeping clocks, genuine timeout,
insufficient or missing BAR, ownership conflicts, bus mastering, and
partial operation cleanup. Positive results from these fixtures are
not hardware verification. On the ThinkPad, the first acceptance
criterion is an observed 8265 CLOCK READY. Then move to real DMA and
ALIVE, followed by scanning and association.

The clock sequence follows the legacy INIT_DONE/MAC_CLOCK_READY behavior
in [Intel's kernel transport](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-io.c),
using only [UEFI PCI I/O services](https://uefi.org/specs/UEFI/2.10/14_Protocols_PCI_Bus_Support.html)
during this diagnostic phase.

### Receive preparation for a real ALIVE

While Trial 8 awaits its physical result, an off-device test now encodes
the legacy 256-entry RX ring in one aligned 36-bit DMA mapping. It
reserves eight slots, separates status from payload pages, and accepts
an ALIVE reply only from newly completed buffers, with packet and
completion bounds. This is a one-shot boot ring, not a data-path driver.
The layout and receive-parser fixtures require no actual DMA. There is
still no hardware binding for the common buffer, ring programming, or
ALIVE verification on the ThinkPad; Trial 8 is unchanged.

Reference: [legacy RX ring programming](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c).

### Physical Trial 8 result and ownership follow-up

The owner saw `8265 CARD IN USE` after the test on the X1 Yoga 3rd Gen.
That is a completed diagnostic refusal, not a failed F4 keystroke or a
Wi-Fi connection. The Trial 8 label combines multiple device matches,
pre-existing firmware ownership, refusal of the PCI I/O lease, an already
enabled bus master, and a busy MAC. It does not identify which condition
occurred on this ThinkPad. Repeating the same Trial 8 check will not
disambiguate it. Do not disconnect a firmware driver or clear a PCI
master just because the generic message appeared.

The source now distinguishes these outcomes without weakening the guard.
On startup it uses read-only config and protocol ownership evidence when
available. F4 can reopen the saved result; it cannot repeat the write
operation after a result on that boot. No new owner build is implied.
Mock UEFI tests check that occupied, ambiguous, and refused cases do not
write controller registers or enable decode.

Independent of the ownership investigation, the next stage now has a
tested EFI coherent-memory allocator and mapper. It uses the *device*
address returned by EFI, refuses short or out-of-range mappings, and
retains pages if a live device has not been proven idle or Unmap fails.
This helper is not wired to a radio. It does not provide physical access,
enable DMA, or change the signed Trial 8 artifact.

### Trial 9 physical result to collect

Trial 9 delivers the granular status in a centered diagnostic window.
On the same ThinkPad, run the clock test once and record the exact
result, not just whether the top-bar key worked. For firmware ownership,
a refused lease, or already enabled bus mastering, the safe path is to
design a quiescent handoff rather than force a pre-boot takeover.
A ready clock would permit moving toward controlled DMA and ALIVE.
Neither scenario is a Wi-Fi connection, and trial images do not scan or
request a password.

### Integrated initialization test, not included in Trial 9

The next bring-up engine now runs the pinned initialization image through
the coherent-memory, transfer and receive modules together. A transport
must prove ownership before mapping, acknowledge the correct ticket
before each staging buffer reuse, and establish idle DMA before release.
The engine stops after the initialization ALIVE; it starts no firmware
runtime or RF activity. An uncertain stop retains the DMA buffers rather
than risking reuse.

The host test uses the known API-36 image with a mock controller. It
covers all eleven initialization chunks, delayed ALIVE, stale transfer
acknowledgments, RF block, short DMA mappings, timeout, and a teardown
that must quarantine buffers. The production PCI interrupt, power and
DMA-engine callbacks are still absent from owner builds. Neither Trial 9
nor this source checkpoint establishes a ThinkPad connection.

### Trial 10 physical firmware binding and offline report

Trial 9 on the ThinkPad displayed **8265 FIRMWARE OWNER** and
**NO NETWORK CONNECTION**. This is a read-only ownership refusal from
an actual Boot Services PCI protocol open record. It is not an active
Wi-Fi link. The build would have reported an EFI WLAN service instead
if one of the two global Wi-Fi protocols had been found. The owner
driver's bound descendants and simple-network capability were not
identified by that screenshot.

Trial 10 keeps the guard and records the exact controller, by count
only, and whether it or a child directly linked in that controller's
open records exposes Wi-Fi, Wi-Fi II, or Simple Network. It does not
claim, detach, reset or probe unrelated adapters. These bits indicate
protocol presence, not association, leases, HTTP, or internet. Once
the owner runs the clock test, L or Show Report generates a plain-text
QR. Scanning it needs only the owner's phone, not a laptop reboot or a
network connection on Voramnia. Nothing is transmitted by the OS.

The versioned summary is `VORA-WIFI1` with trial and result (T and R),
match count (N), ownership-known flag (O), driver, child and exclusive
open-record counts (D, C, X), PCI flags (P: readable, memory decode, bus
master), and controller-linked service flags (S: Wi-Fi, Wi-Fi II, SNP).
It does not encode addresses, handles, device paths, serials, network
names, passwords, or Notes. `tools/verify_wifi_report.py` decodes it
offline. No safe native takeover or production telemetry receiver is
included.

References: [UEFI Boot Services](https://uefi.org/specs/UEFI/2.10/07_Services_Boot_Services.html)
and [UEFI network protocols](https://uefi.org/specs/UEFI/2.10/24_Network_Protocols_SNP_PXE_BIS.html).

### Isolated stop-only handoff fixture

The experiment checks the current device and firmware owner separately
from the QR. A QR is evidence for planning, never authorization or an
identity to pass to firmware. The experiment only plans a stop for one
8265 PCI function with I/O, memory decoding, and bus mastering disabled.
It declines unknown protocols, additional owners and children, exclusive
opens, and PCI I/O clients other than the one bound driver. The allowed
legacy device-path lookups are passive; a managed device-path client also
blocks the stop. It checks the same PCI I/O interface, controller, and
driver again after confirmation.

The plan is single use and calls `DisconnectController` with the exact
controller and exact driver, not a wildcard or an exclusive open. A
successful EFI return is not proof of release, so the experiment rereads
ownership and PCI command state. An uncertain result is terminal for
that attempt; it never resets the device, forces a claim, writes a BAR,
or enables DMA. A verified release still does not prove that a DMA
engine is idle or that the actual ThinkPad firmware agrees to stop.
Recovery and an on-device clock test before any DMA setup remain
separate gates.

Host tests exercise the refusal and cleanup branches. To reproduce the
real Boot Services call with a **synthetic** card, build
`make build/handoff-fixture.img` and boot it only in QEMU/OVMF with
`-device isa-debug-exit,iobase=0xf4,iosize=4` and networking disabled.
Exit status 33 means the fixture rejected changed PCI state, stopped
exactly the synthetic binding, verified release, and refused a replay.
The fixture is not an owner update and is not linked into the usual
USB image. No physical firmware stop or Wi-Fi connection is claimed.

Reference: [UEFI driver Stop and controller disconnect](https://uefi.org/specs/UEFI/2.11/11_Protocols_UEFI_Driver_Model.html).

### Trial 11: optional 8265 release and bounded clock check

The offline, signed USB chooser embeds the exact tested Trial 10 EFI and
a separately built clock-test application. Trial 10 is the default on
every boot. Selecting the test requires T, then Y at the second prompt.
Nothing records that choice. After the experimental application starts,
the chooser never starts Trial 10 in the same session, even if the
application returns. Power off and let the USB default to Trial 10 again,
or unplug the USB to boot the untouched host system.

The optional app checks the specific firmware binding, verifies it
released the card, then tries to claim only the same PCI I/O interface.
Before any clock write, it verifies that only its own claim is present,
that PCI bus mastering is off, and that a usable memory BAR is assigned.
The clock test temporarily requests memory decoding if needed and
restores the changed PCI and clock state. It does not reset the card,
start DMA, upload firmware, scan radio channels, join Wi-Fi, or write a
disk. The physical Lenovo firmware may refuse Stop or fail to respond;
the opt-in and recovery path are intentional.

The report `VORA-WIFI2 T=11 H=00 R=03` is the expected no-card VM case.
`H=00` means no release was verified, `H=01` means release was verified,
and `H=02` means power off before another attempt. `R` remains the clock
result code. This QR contains only those small state codes and is not
automatically transmitted.

QEMU/OVMF verified that a separately built non-returning test did not
survive a reset, that cancellation and no input boot the exact Trial 10
payload, and that the real test rejects a VM without an 8265 and renders
a decodable QR. Host tests with a simulated 8265 verify successful
release/claim/clock/cleanup and the unsafe failure paths. None of those
is a physical 8265 startup or a Wi-Fi connection.

### Native PCI initialization checkpoint (lab only)

The firmware test can safely refuse before even attempting its Stop.
The native path keeps that guard and does not disconnect a firmware
driver. Before the final EFI memory-map fetch it copies only a candidate
PCI location, assigned control BAR, command flags and class/revision.
An EFI PciIo pointer or handle never crosses `ExitBootServices`.

After the kernel exits boot services and sets up its own page tables,
it re-enumerates PCI and requires exactly one identical Intel 8265.
Changed identity, BAR assignment, translated addresses, active bus
mastering or message-signalled interrupts, malformed capabilities, and
non-D0 power all refuse. Only the one required control page can be
mapped uncached, and only if it is not already mapped and overlaps no
RAM or firmware runtime memory. A prepared page is not evidence that
the NIC is initialized or that its internal DMA engines are idle.

`make USB_TRIAL=1 NATIVE_8265_LAB=1 test` runs host cases for the matching
and refusal paths. `tools/native_wifi_gate.py` checks the resulting
storage-disabled USB in OVMF: it enters the native
kernel, reports no 8265, and continues the desktop. This checkpoint
does not read or write the device control page, write PCI configuration,
enable DMA, upload firmware, connect to a network, or alter the owner
USB. The bounded clock transaction is also tested with a simulated
transport. It revalidates the mapping and card, enables only Memory
Space while masking INTx, checks the expected state before each
control-register access, and verifies cleanup on success and timeout.
It never enables bus mastering and refuses to change an unexpected
live command word. Native physical timing and PCI/MMIO access callbacks
are not wired; the transaction is not linked into the bootable lab or
the owner USB. Firmware upload remains a separate milestone.

References: [UEFI PCI BAR and location interfaces](https://uefi.org/specs/UEFI/2.10/14_Protocols_PCI_Bus_Support.html),
[UEFI boot services lifetime](https://uefi.org/specs/UEFI/2.10/07_Services_Boot_Services.html).

### Trial 12: native clock test with an offline result screen

Trial 12 uses the same signed, two-key boot chooser and leaves exact
Trial 10 as the default. When selected, the isolated candidate exits EFI
boot services and uses kernel PCI configuration and uncached MMIO,
without requesting a firmware-driver release. The initial screen
identifies the native path before any clock or command writes.

The candidate does not activate the card unless PCI identity, BAR,
capabilities and power pass the native checks and paging is owned by the
kernel. It also needs a verified, moving timer: hardware-reported
invariant TSC frequency or the fixed ACPI PM I/O counter. Both wait paths
are bounded and do not program a timer. The PCI adapter changes Memory
Space and INTx masking only, via a 16-bit Command write; it never
enables bus mastering or writes the adjacent PCI Status word. The
control path may toggle INIT_DONE and restores it and the Command word
when verifiable. It does not reset the hardware, upload firmware, start
radio activity, use the network, or touch internal storage. A reported
clock-ready result is only a prerequisite for firmware startup.

The offline code is `VORA-WIFI3 T=12 P=xx R=xx D=xx`: P is the native
check, R the clock outcome (00 means not attempted), and D the timing
source (00 not used, 01 ACPI PM, 02 CPU reference). For example, the
no-card OVMF test reports `VORA-WIFI3 T=12 P=01 R=00 D=00`. No addresses
or private data are encoded. No test result survives a power cycle
unless the owner photographs it.

References: [ACPI PM timer](https://uefi.org/specs/ACPI/6.5/04_ACPI_Hardware_Specification.html)
and [CPUID timing calculation in Linux](https://github.com/torvalds/linux/blob/master/arch/x86/kernel/tsc.c).

### Native firmware-startup checkpoint (not an owner build)

The INIT-only upload state machine now accepts either an EFI buffer
provider or a native one. The new provider checks the platform DMA
remapping description, excludes firmware-reserved ranges, reserves
one dedicated extent below 4 GiB for the RX queue and staging buffer,
and verifies remapping state again before exposing it. With an opted-in
DMA-protection platform, active remapping or a protected range, the
prototype refuses rather than disabling anything. An identity-address
check is not an IOMMU isolation domain. No firmware remapping registers
are written, and a failed hardware shutdown must retain the extent
instead of putting it back into the allocator.

The legacy receive helper programs only channel 0, fences its descriptor
and status buffers before the doorbell, and polls for idle with a bounded
shutdown. RX idle is not proof that the upload service channel, firmware
processors, or PCI mastering have stopped. The native kernel still
needs real VT-d register/CPU mapping callbacks and a complete device
transport with verified stop behavior. No pieces of this startup path
are linked into Trial 12. Do not disable platform protections to test it.

Off-device tests use the exact pinned API-36 bytes, cover all eleven
INIT chunks and a synthetic completed ALIVE, and verify that remapping
changes, corrupt tables, disallowed allocations, stale acknowledgments,
and uncertain shutdown all refuse or retain buffers. No firmware
binary is copied into the repository or attached to an owner update.

References: [Intel VT-d architecture](https://cdrdv2-public.intel.com/831418/vt-directed-io-spec.pdf),
[legacy 8265 RX setup in Linux](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c).

### Trial 13: read-only hardware check before firmware upload

Trial 12 verified clock access. Firmware transfer also needs the full
two-page PCI control aperture and a known memory protection policy.
The optional Trial 13 native boot checks the current 8265 PCI state
and its assigned BAR size, reads the Intel VT-d units from uncached
pages marked read-only when the platform permits, and reports its
findings. It does not read or write the 8265 BAR, configure DMA, upload
firmware, associate with Wi-Fi, or write to storage. No BIOS setting
should be changed. When policy or existing protection is active, the
driver needs a compatible DMA mapping path, not a BIOS workaround.

`VORA-DMA1 T=13 P=xx D=xx N=xx B=xx` reports the PCI preflight, VT-d
state, number of inspected or enumerated units, and whether the full
BAR size was verified. D00 is unknown, D01 an inactive translation
path, D02 active protection, D03 required protection, and D04 no verified
coverage for this path. D01 is not
a permission to initiate DMA or proof the firmware engines have stopped.
The package keeps the exact Trial 10 default and requires T, then Y.

The separate, unlinked Flow Handler transport now verifies fresh
completion after each service doorbell, progresses both firmware
processors, and checks the device's master-disabled acknowledgment
before restoring an uncertain SRAM bank. A timeout or a missing idle
acknowledgment cannot release DMA memory. These sequences are tested
with a register model only and remain out of the owner bundle until
the physical mapping and trusted bus-master binding are complete.

Reference: [Linux legacy 8000-series upload and master stop](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c).

### Native INIT preparation (development checkpoint, not a release)

The read-only Trial 13 result is not a DMA permission token. A future opt-in
INIT child must repeat native PCI, D0, and DMAR checks on the same boot.
`iwl8265_platform_prepare` wires the verified platform callbacks without
enabling PCI memory decode, bus mastering, the radio, or host interrupts:

- Both 4 KiB Flow Handler BAR pages must be free of prior mappings and RAM,
  reserved, or EFI runtime overlap before the kernel maps either page UC.
- VT-d observations come from read-only identity mappings; prepare and expose
  can re-read each unit instead of reusing the UI's previous conclusion.
- The staging and RX reservation must fit one non-runtime conventional
  EFI WB range below 4 GiB, be allocator-owned and avoid reserved DMA
  regions. The CPU mapping is checked across the entire extent, including
  both sides of 2 MiB boundaries, not just the first address.
- The current tests refuse active or unknown remapping, preexisting BAR
  aliases, an unsafe second BAR page, mismatched page types and permissions.
  They don't emulate the 8265 itself; the physical USB still runs Trial 13.

Still required before trying INIT on real hardware: the bounded 8265
ownership/NIC-access state machine, exact PCI Command transitions at the
DMA handoff, and a verified shutdown before releasing or reusing DMA memory.
The INIT test must not start ordinary TX queues or associate with an access
point. If quiescence cannot be shown, keep buffers reserved until power-off.

### Trial 14: first native Intel INIT attempt

This optional child, gated by `INIT_8265_TRIAL=1`, runs only after the signed
USB chooser gets T then Y. Exact Trial 10 remains the default. On physical
8265 hardware it can temporarily claim device access, load the original
Intel API-36 INIT sections, wait for the first authenticated-image ALIVE
notification, then stop the engines and verify containment. ALIVE confirms
only firmware startup; network scan, association, IP and updates are absent.

The installer stages an unmodified, digest-pinned firmware file from the
local Linux installation, an explicit local path, or the version-pinned
public linux-firmware archive. The package and source tree do not redistribute
the firmware. The EFI child reads only `\\VORAMNIA\\FW8265.BIN` on its
booting USB and checks the exact size and hash. The native upload core checks
the hash again before making any flash-independent device changes.

Native startup requires the same 8265 PCI function, BAR, power and interrupt
state and the same boot's inactive DMA remappers. Device ownership and the
MAC lease have bounded waits; there is no forced management-engine takeover.
Only the firmware service channel and a finite RX queue are used. Bus
mastering is armed only after safe buffers, quiet queues, and another live
policy check. On uncertain shutdown, the test attempts to clear only its own
BME bit and leaves all exposed buffers reserved until power-off. It never
uses ordinary TX queues, sends network commands, or changes BIOS settings.

The signed USB install, cancellation, tampered signature, tampered firmware,
and Trial 10 restore were checked against a disposable replica. OVMF checked
read-only firmware acquisition, rejection of altered firmware, the no-card
report and unchanged Trial 10 recovery. The authentic Intel input completed
eleven transfers and received simulated ALIVE through the combined register
model, which also exercises policy change, queue contention, stale completion,
timeout and uncertain shutdown. First actual card response is not yet known.

`VORA-INIT1 T=14 P=pp D=dd L=ll A=aa R=rr C=cc` reports the PCI result,
current DMA policy, last link stage, boot outcome, timer and acknowledged
chunk count. It contains no MAC address, SSID, password, or user file data.
Power off when finished or if it stalls; no state from this test is needed
to reach the known-good desktop.

References: [Intel's PCIe driver startup and shutdown](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c)
and [Intel 8265 device configuration](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/cfg/8000.c).

### Trial 15: match the legacy 8265 service completion path

Trial 14 could report zero acknowledged chunks without distinguishing whether
the first descriptor was posted or why it failed. Trial 15 posts only
the reviewed service request and releases MAC access before polling the CSR
TX summary, matching the upstream 8000-series legacy driver. An unasserted
raw Flow Handler bit is not a reason to discard an otherwise fresh CSR
summary; raw status alone still cannot advance the transfer. Stale summary,
ordinary TX activity, interrupt-mask drift and controller errors are refused.
The extended SRAM bank and staging window stay reserved until verified
completion or shutdown. Uncertain shutdown still quarantines the buffers.

The new `VORA-INIT2 T=15 P=pp D=dd L=ll A=aa R=rr C=cc X=xx F=ff`
report adds the specific transfer step and four flags: request written,
fresh CSR summary seen, raw TX bit seen, and controller error seen. No
raw register contents, device addresses, or personal data are reported.
The signed installer requires the active Trial 14 version and reuses its
verified firmware. Exact Trial 10 remains the normal boot.

The register model deliberately provides a valid CSR summary without a raw
bit, and only after releasing MAC access. Raw-only and stale status remain
negative tests. A real hardware response still requires the physical trial.

References: [legacy firmware upload and MAC lease](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c),
[legacy TX completion interpretation](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c).

### Trial 16: validate the 8265 startup prerequisites and retain fault class

Trial 15 on the ThinkPad posted the first service descriptor, then observed
a device-error bit without any transfer acknowledgement. It verified its
shutdown. The old fault flag did not say which error register lit up, so it
does not prove a bad address, bad payload or DMA problem.

Trial 16 applies the 8000-family MAC revision and radio SKU settings from
the live revision and the exact pinned Intel image. It clears the two
firmware mailbox handshake bits checked by the reference driver before
arming the transport, then checks the physical radio switch again. It
cannot override a physically blocked switch. The previous SKU bits are
restored during safe shutdown; unrelated ownership bits are preserved.
References: [Intel MVM startup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/ops.c#L72-L130)
and [PCIe firmware startup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c#L1350-L1419).

The offline report becomes `VORA-INIT3 T=16 ... E=hh`. Only the following
fault categories are exported, as a hex bitmask: 01 DMA hardware, 02
microcode, 04 thermal, 08 flow handler, 10 read-only TX detail available, 20
internal address, 40 host word count, 80 ordinary queue detail. A zero
detail field does not rule out a read failure. No status is written back
to discard a fault, and no raw memory, network credentials, identifiers,
traffic or system logs are reported. No changes were made to bus mastering
or quiescence guards, quarantine, firmware pinning, or the fallback.

### Trial 17: reserve the legacy Keep Warm DMA page before startup

On the real ThinkPad, Trial 16 submitted the first firmware transfer and
observed a DMA hardware fault with no acknowledgement. Its read-only Flow
Handler detail did not implicate an internal address, word count or normal
TX queue. This finding does not identify the reason for the fault.

The driver audit found that Voramnia had no Keep Warm page. The
[Intel Flow Handler specification in Linux](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-fh.h#L24-L41)
describes it as a required coherent, aligned 4 KiB page for the legacy TX
and RX engines. The [Linux startup path](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/tx.c#L879-L929)
programs its pointer before firmware transfer. Its omission is a concrete
driver defect; the hardware test must still confirm whether it caused the
observed error. No other packet TX queues or firmware features are enabled.

The native allocator explicitly reserves the additional page outside the
RX ring and firmware staging, verifies the entire reservation is identity
mapped write-back RAM and outside reserved DMA ranges, and zeros it before
publishing it. Install and verify its pointer with PCI bus mastering off.
Only restore the prior pointer after a verified stop and BME clear. If
hardware or the pointer changed unexpectedly, do not overwrite the new
pointer and do not reuse the pages. This still refuses active or required
VT-d translation; it does not turn off protections or change the BIOS.

The offline report becomes `VORA-INIT4 T=17 ... E=hh H=hh`. H is the
difference between read-only snapshots of endpoint status from before
DMA arm and after a failed firmware transfer, before shutdown. Bit 0 says
that both snapshots succeeded. Bits 1–3 group new parity, abort, and
system-error latches; bits 4–7 report the four PCIe device error classes
(correctable, nonfatal, fatal, unsupported request). H=01 means no new
endpoint latches, not proof that no bus error occurred. H=00 is unavailable
or not sampled. No config-space error bits are written or cleared.

The register-model regressions cover the authentic pinned INIT image,
including its exact first descriptor, the Keep Warm page established before
BME and RX, bad pointer geometry, reserved-page overlap, a fault during the
pointer write, changed pointer and failed teardown, and stale PCIe latches
versus fresh faults. OVMF verifies boot, signed image/fallback behavior and
refusal without an 8265; it does not emulate the Intel radio.

### PCIe investigation checkpoint (source only, not a boot release)

Trial 17 still failed before acknowledging the first firmware chunk. It
showed new nonfatal and fatal PCIe Device Status flags between the pre-DMA
snapshot and the error. These flags do not identify the failing PCIe
transaction or prove faulty hardware. The interval included RX setup as
well as submission of the first firmware chunk.

The next native checkpoint must distinguish two intervals: DMA/RX setup
before submitting a chunk, and submission through the first outcome. Read
the adapter and its unambiguous upstream link partner independently, and
take the last snapshot before retiring the DMA reservation. Use only a
firmware-described, uniquely attributed, proven read-only view of PCIe
configuration space. Never widen the existing legacy CF8 view or guess an
ECAM base. Do not acknowledge error status, log PCIe header dumps, change
ASPM or reset the port as a diagnostic shortcut.

The host-tested `pcie_aer_read` module interprets bounded extended
capabilities from a caller-provided read-only view. It rejects cycles,
duplicate capabilities, unreadable or changed snapshots, and reports
only new fault classes, not raw packet headers. It has not been connected
to live native config-space reads yet. The expected interpretations:

- Link or replay failure: verify link state and root port first.
- Completion timeout or abort: compare phase and link partner before
  changing any DMA address or programming.
- Unsupported request or malformed packet: inspect the transaction
  setup against the working driver; do not mask the error.
- Internal error: inspect adapter setup and first failing phase.
- Missing, unchanged or reset sample: not evidence a transaction was safe.

See [Linux PCIe AER register definitions](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L713-L747).

The optional `python3 tools/voramnia_wifi_baseline.py` captures the same
adapter and upstream link speed, width, power state and available PCIe error
counts from a normal Linux boot. It reads selected sysfs attributes only,
requires no sudo or network, and emits no MAC address, SSID, interface name
or machine identifier. Its counts are a Linux baseline and cannot recover
what happened in an earlier Voramnia boot. This checkpoint does not change
the Trial 17 binary, the USB, Pop!_OS, or the ThinkPad.

### Lab 18: read-only, phased fault isolation (not a field release)

The installed Linux reference produced an active 8265 on its rated
2.5 GT/s x1 link; the adapter and upstream port reported no PCIe errors
since Linux boot. This supports focusing on the Voramnia startup
difference. It does not identify which transaction failed in Trial 17.

Lab 18 uses firmware MCFG plus the UEFI memory map to look up at most two
4 KiB configuration pages. It checks the exact PCIe adapter and uniquely
attributed direct upstream port against the first 256 bytes of legacy
configuration. Absent, ambiguous, overlapping, writable, firmware
runtime, and non-MMIO/reserved ranges are not mapped. The tables are
uncached/read-only and the native observer requires supervisor write
protection; it does not write AER status. See
[Linux’s x86 ECAM address calculation](https://github.com/torvalds/linux/blob/v6.12/arch/x86/pci/mmconfig-shared.c#L64-L88).
Missing AER is explicitly unavailable, not “zero errors.”

The lab separates (1) the interval from before bus mastering through
Keep Warm and RX setup and (2) a firmware transfer interval, for each
port. An adapter nonfatal/fatal status newly latched in interval 1 stops
the trial before it ever submits the first firmware request. Shutdown and
the previous DMA safeguards are unchanged. A missing observation cannot
authorize unsafe access; it only omits the new diagnostic.

An offline report ends with `J=aaaaaaaa`, four hex bytes: adapter setup,
adapter transfer, upstream setup, upstream transfer. The transfer interval
is the first attempt, or the attempt that later failed. 00 is unknown.
High bit 80 means a valid AER comparison and its seven known fault classes;
40–5F without bit 80 is paired adapter Device Status only. No unique
identifiers or raw packet headers are printed in this output.

The signed Trial 18 kit contains the byte-identical VM-tested Lab 18 payload.
It deliberately makes no additional PCIe, IOMMU, or radio changes; the
hardware test is to distinguish the failing phase. Packaging does not
claim a ThinkPad pass or a working Wi-Fi connection.

### Lab 19: stop at a failed setup gate (not a field build)

On the ThinkPad, Trial 18 saw a new fatal endpoint Device Status flag
within the DMA/receive setup interval before a service descriptor was
posted. The stage included BME enable, RX setup and embedded CPU release,
so it did not pinpoint which caused the fault. No firmware chunks were
sent. The shutdown could not be verified; use a full power-off and do
not repeat the Trial 18 test. The reference Linux link had no reported
errors. Neither result establishes a physically damaged device.

The next lab checks the read-only endpoint status at distinct boundaries:
before allowing bus mastering, after enabling it, after starting RX while
the embedded CPU is still held, and after releasing the CPU. It refuses
a stale severe baseline or missing baseline before arming. A newly
severe endpoint status or loss of valid readback after arming cuts PCI
bus mastering via the exact owned Command bit without trying to wake the
adapter or restore live pointers. An exact Command readback establishes
only that new bus mastering is off; it never permits releasing DMA memory
or reporting a clean stop. All buffers remain reserved until power-off.
If Command readback is unavailable, quarantine persists. This does not
reset the PCIe link, clear fault latches, or relax the DMA guards.

The RX ring and status area are now checked again against the published
physical reservation before exposing any pages to the device. Regressions
cover a fault after BME but before RX, a fault after RX but before CPU
release, retaining quarantine when the device is unresponsive,
and pointer/stale status errors in the ring. The Lab 19 offline stamp is
the Lab 18 phase report with one final digit appended to J: 0 emergency
not used, 1 exact PCI BME clear verified but memory still held, 2 clear
not verified and memory still held. Lab 19 is not a Wi-Fi fix or an
owner installable update.

### RX Lab 20: use the reference 8265 receive startup (not a field release)

Trial 18 identified a severe PCIe error in the interval containing BME
enable, RX setup and CPU release, before firmware upload. Lab 19 added
emergency containment and separate observation boundaries. This change
targets the receive path itself rather than just adding error labels.

The [OpenBSD 8265 single-queue path](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c#L2147-L2188)
initially advertises only eight receive buffers. Both that path and the
[Linux legacy RX setup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c#L850-L900)
select destination host in the local RX engine and program a byte-wide
coalescing timer. Previous Voramnia trials advertised 248 buffers at
once, did not select the local destination, and left that timer as-is.
This lab follows the eight-buffer bootstrap and reference register mode.
PCI INTx, MSI and MSI-X stay disabled; selecting the local destination does
not deliver a CPU interrupt, and the demo still polls the memory ring.

Reserve one descriptor/status page and eight packet pages instead of
257 pages. The hardware descriptor ring remains 256 entries; every slot
beyond the eight posted buffers is zero and may not be used or reused in
this bootstrap. All addresses are verified before exposing the reservation.
Prime the receive pointers and verify their readback while BME is still
off and RX disabled; only then admit DMA. Recheck before enabling the RX
engine, verify the documented setting, set the coalescing byte without
touching its neighbor, and post the eight-entry index. Any failed readback
or new severe endpoint flag follows the existing early-stop and quarantine
rules. No forced power setting, ACPI/VT-d change, interrupts, or new normal
TX queue is introduced. This change is not evidence that the physical
8265 fault is fixed; the ThinkPad remains off the active-radio test path.

### Route Lab 21: verify the complete DMA route (not a field release)

Earlier native trials enabled the Intel 8265 function as a PCI bus master
but did not check its upstream PCIe port. The
[Intel 7th/8th-generation mobile platform register reference](https://www.intel.la/content/dam/www/public/us/en/documents/datasheets/7th-and-8th-gen-core-family-mobile-u-y-processor-lines-i-o-datasheet-vol-2.pdf#page=839)
describes how the root port can accept CPU-side traffic yet reject upstream
device memory requests when its own Command BME bit is clear. The
[Linux PCI core](https://github.com/torvalds/linux/blob/v6.12/drivers/pci/pci.c#L1982-L2021)
ensures bridge forwarding separately from endpoint driver setup. Linux's
successful startup therefore does not tell us whether this firmware boot
already allowed upstream transactions. The symptom and code difference
make this a concrete candidate, not a hardware diagnosis by themselves.

Require a directly attributed, live Gen1 x1 link on an Intel integrated
root port, exact identities/readback, and an unchanged path throughout
startup and upload. If forwarding is already open, never modify the
port. If closed, only the expected Intel built-in root-port family, one
exact secondary bus, no other enumerated or hidden PCI function, D0, no
active MSI/MSI-X, and no armed root/slot/legacy interrupt route may qualify.
Keep the endpoint BME off until this check succeeds. Only the root port's
16-bit Command.BME bit may then be changed, preserving the adjacent W1C
Status register and all power and error controls. Restore only a change
made by this trial, after endpoint shutdown or containment, and never
release memory on an unverified restore. Retain the eight receive buffers,
read-only IOMMU checks, and no automatic retry. Refuse ambiguous or shared
routes without programming the endpoint's DMA engine.

Route Lab 21 appends a tenth J hex digit to the Lab 20 report: 0 not
checked, 1 already forwarding, 2 opened and read back, 3 refused, 4
changed/disappeared, 5 restore uncertain. A synthetic host fixture checks
closed and already-open routes, false or additional functions, interrupt
and power restrictions, readback after partial write and safe refusal
during restore. This is a lab checkpoint, not verified hardware Wi-Fi.

For the owner's “likely to work” bar, passing a mock upload is not
authorization to distribute a hardware kit. A boot that can only stop or
show another QR is an internal diagnostic. For a working Wi-Fi preview,
require strong evidence on the actual supported hardware path, an
implemented and tested scan/join/IP path, the tested recovery path, and
explicit offline-only failure behavior. A temporary Linux-backed option,
if the owner chooses it, is a separate experiment with its own boot and
network tests and must not be represented as a native Voramnia release.
