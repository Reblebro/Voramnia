# Native 8265 audit: what is implemented and what is missing

Scope: current Voramnia path from EFI entry and PCI configuration through
native hardware startup, firmware, RF control, network, and owner updates.
Compared with the Intel Linux iwlwifi 8000-family transport/MVM driver
and OpenBSD iwm. This is not an audit of unrelated Voramnia UI or apps.
No Linux runtime is being added. Do not issue a field kit that only
reaches a boot report; the owner wants a credible working Wi-Fi build.

## Confirmed defect fixed

The API-36 firmware blob contains **two different four-byte TLVs**:
18 (firmware flags) holds `0xfbfb4b7f`; 23 (PHY SKU) holds `0x00330018`.
Previously the radio setup used the low bits from 18. That yielded
`0xfc00` in the radio type/step/dash fields, instead of `0x9000` from
the correct record. The device setup did this **before** the failed upload
interval. A real fault is thereby corrected, but we do not yet know
whether it caused the ThinkPad's particular PCIe error. Trial 15 failed
before this programming was introduced, so the correction cannot explain
all of the earlier failures.

`iwl8265_fw_profile.c` now authenticates and parses the actual radio
record, capability bitmap, command-version table, scan limit and paging
size. Native setup uses the parsed PHY SKU and the adapter's live
revision, changing only the already-scoped masked interface fields.
No signed kit is released. A host fixture checks the actual pinned
Intel image, both distinct TLVs and derived values, and that a modified
image does not supply a profile.

References: [Intel TLV assignments](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/file.h#L62-L85),
[Linux radio-field programming](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/ops.c#L72-L121),
and [OpenBSD firmware metadata parser](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c#L815-L876).

## Audit by layer

| Layer and local code reviewed | State and next requirement |
|---|---|
| `boot.c`, `uefi_iwl8265_native`, `iwl8265_native`, `pci`, `pcie_ecam`, `iwl8265_route` | Device ID, D0, BAR trust, upstream topology, quiet IRQ state and link route checked. Actual root-port forwarding state at the failing native boot is unknown. Only an isolated supported route may be changed by the lab. |
| `dmar_guard`, `dmar_native_preflight`, `vm`, `iwl8265_native_platform`, `iwl8265_native_dma` | Verified identity mapping, private aligned write-back reservation, no unsupported VT-d policy change. PCI bus mastering and DMA memory lifetime are separate. After an uncertain stop the reservation is quarantined. Real hardware setup/DMA completion still unverified. |
| `iwl8265_link`, `iwl8265_legacy_rx`, `iwl8265_rx`, `pcie_aer_read`, `native_init_trial` | Reference first eight RX buffers with validated addresses, explicit timing byte, root route and staged fault gates. The RX setup phase in Trial 18 included several operations and stopped before a firmware request. Lab containment changes do not prove hardware success. |
| `iwl8265_fw`, `iwl8265_upload`, `iwl8265_fh_transport`, `iwl8265_boot_core` | Firmware provenance is an exact pinned hash, followed by dual-CPU descriptor and host-model completion, then ALIVE and immediate teardown. No physical ALIVE seen. Existing 500 ms per-transfer and ALIVE polls are shorter than Intel's reference waits (5 s firmware chunk, 2 s ALIVE); address a bounded elapsed-time policy before field testing so transfer-pending cannot become a false startup failure. |
| Host command queue and NVM | Reference drivers take the scheduler base from ALIVE, enable the command queue and read NVM before PHY/calibration. Current native path has no live command queue and frees buffers on a clean ALIVE. The new offline, read-only NVM codec checks one exact firmware queue sequence, bounds all section reads and excludes raw identities from reports. Lab 23 adds an offline model of the command ring and reply dispatch. Hardware still needs owned DMA, scheduler setup, ongoing RX, and calibration. |
| Runtime firmware and regulatory | Pinned metadata advertises DQA, location-aware regulation and UMAC scan, a 52-channel scan list limit, and 0x27000 bytes of firmware paging. These are capability data, not permission to transmit. Need validated board NVM constraints, regulatory handling, calibration persistence through a controlled INIT→runtime reset, and runtime paging before scanning. No live code promises a band, channel or power. |
| Scan, join and IP | No native firmware scan path, network association, WPA handshake, packet RX/TX, DHCP, DNS or HTTPS on this branch. User input and QR findings do not imply a transport. Require a scan with real networks, a join with local credential entry, then actual IP and HTTPS. |
| Updates and recovery | `offline_update`, `uefi_relay_lab` and the USB tools cover authenticated policy and recovery fixtures; they do not supply native Wi-Fi networking. Keep explicit manual approval, signed staging, and verified fallback. The installed Pop!_OS and internal disk are not targets of these labs. |

Command/NVM and time references: [Intel firmware INIT and ALIVE sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c),
[read-only NVM request/reply ABI](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/nvm-reg.h#L55-L127),
[Linux management of NVM reads](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/nvm.c#L66-L132),
and [OpenBSD iwm](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c).

## Gate order

First requalify safe early PCIe/receive setup before asking for any
physical radio test. Develop the host command scheduler against a bounded
model, then use the firmware profile and the new read-only NVM codec to
prove INIT and collect the board limits without generating traffic.
Only then change to runtime firmware and add passive scan, owner-selected
association/security, and IP. A simulated ALIVE or successful USB boot
is not sufficient for the owner's field-release threshold.

## Lab 23: post-ALIVE command queue, not enabled on hardware

The native command-transport model now takes a valid legacy ALIVE frame
and a separately read scheduler base, rejects disagreement or an
out-of-window scheduler context, and builds the Intel 8265 legacy queue
0 DMA descriptors for the read-only NVM requests. One request may be
outstanding. It checks the address, lengths, queue, and read opcode
again before returning the next doorbell value. Cached NVM is never
written. Packed receive pages are checked for bounds and legacy RX
queue 0; unrelated notifications and stale replies cannot advance the
request. A timeout, malformed matching reply, or descriptor mismatch
requires stopping the epoch, not recycling still-owned DMA.

The original pinned firmware provides the lab's ABI metadata. The
ALIVE and NVM packets come from a synthetic adapter fixture, not the
firmware or the ThinkPad. The fixture exercises six required/optional
section reads and the extra end-of-section request for a full block,
including transfers using the high nibble of a 36-bit bus address.
The implementation has no register I/O and is not linked into the
field-trial EFI; nothing new is enabled at boot.

Reference comparison: [Linux transport post-ALIVE setup and command
enqueue](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/tx.c),
[legacy TFD format](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-fh.h),
and [OpenBSD iwm](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c)
(`iwm_post_alive`, `iwm_send_cmd`). These support the layout and
ordering, not a claim that the next hardware start will work.

Still required before safe hardware integration: ownership-bound live
scheduler setup, a verified byte-count allocation, ongoing RX buffer
publication, strict PCIe ownership/fault gates for the additional
engine, and verified teardown of the scheduler before any DMA memory
reclamation. Startup on the real 8265, calibration, scan, and join are
all still unverified. Do not issue a USB update based on this model.

## Lab 24: keep the pre-ALIVE transmit scheduler off

Both the [Intel/Linux legacy TX initializer](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/tx.c#L933-L994)
and [OpenBSD's iwm initializer](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwm.c#L2306-L2338)
explicitly disable scheduler FIFOs before loading firmware.
Voramnia had checked Flow Handler DMA channels but not the separate
scheduler FIFO gate. After verified exclusive ownership and reset, our
native startup now checks that register while endpoint BME is off. If
recognized FIFO bits remain enabled, it zeros only that register and
requires readback. An unrecognized value, stuck register, or changed
ownership stops before DMA. It rechecks the gate before releasing the
embedded CPU, and refuses to free DMA memory if shutdown cannot verify
both the scheduler and the ordinary TX channels are inactive.
The separate firmware-load service channel remains allowed under its
existing checks; there is still no live normal/command TX scheduler.

The older preparation checks required endpoint PCIe status but used
extended AER primarily for reporting. Now a fresh uncorrectable
status on either the endpoint or its immediate bridge halts startup
when that AER view had a baseline. Losing a previously readable
baseline is not proof the route is safe. Old sticky bits and new
correctable-only flags are not treated as new fatal errors. If ECAM
did not provide a baseline, the previous required endpoint-and-route
checks still apply. No AER flags or platform policy are changed.

The register fixture covers a stale enabled scheduler, a register that
will not clear, an unavailable register, a scheduler that reactivates
when BME is enabled, and emergency containment. AER tests cover a new
uncorrectable error seen only at the bridge, correctable-only deltas
and an unavailable previously known view. These are software tests,
not evidence that the ThinkPad's fault is gone. No field kit.

## Lab 25: measured time, capped DMA exposure

The old polling loops allowed roughly 500 ms for a service transfer or
for ALIVE. The [Intel/Linux upload loop](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/trans.c#L638-L659)
uses five seconds for a chunk and the [MVM firmware wait](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c#L23-L29)
uses two seconds for ALIVE. Voramnia now uses measured elapsed time with
those individual ceilings and a separate 15-second aggregate budget
from the first service request through ALIVE. The calibrated TSC or
ACPI PM timer is sampled frequently; the 24-bit PM counter can wrap
several times during the aggregate period. Missing or inconsistent
time and the independent loop limits still terminate the attempt.

Longer does not mean more permissive. The pending service path rechecks
PCIe health approximately each millisecond and immediately before
accepting the completion. Before any further transfer and on each
ALIVE poll, it checks the exact route, endpoint status and any known
read-only AER view. Fresh uncorrectable AER, newly indicated PCI abort,
parity/system error or unsupported request, or loss of a previously
trusted link/view aborts rather than spending the extra time. BME
containment on an unsafe path still quarantines the DMA reservation;
normal timeout still requires verified engine stop before reclamation.
No runtime command DMA or RF transmission is enabled.

Tests exercise late-but-valid chunk and ALIVE events, an ALIVE at
expiry, PCIe failure before acknowledgment, lost/regressing clock,
multiple counter wraps and exact 15-second expiry. The actual firmware
blob is authenticated and used for source data; the hardware replies
are simulated. This timing correction cannot fix the earlier observed
fresh fatal PCIe error and is not a release.

## Lab 26: keep receiving after ALIVE without reusing DMA pages

The original native trial publishes eight receive pages and stops at
ALIVE. The earlier command-ring fixture supplied reply pages directly,
so it did not prove it could keep reading after those eight pages were
used. The new INIT-only receive model stages and verifies disjoint
eight-page batches up to a hard limit of 128 pages. A completed slot is
never reused. It accepts the completion index only between the last
consumed page and the last published page, and rejects aliases between
the receive reservation, command DMA, and private data buffers.

In one host test, an ALIVE packet from a completed DMA page opens the
command queue using an independently matched scheduler base. Seven
cached read-only NVM replies then span three batches. Notifications,
stale responses and bytes in pages not yet marked complete do not
advance the outstanding request. The tests also reject a corrupt
descriptor, regressing or out-of-range completion and bad DMA
aliases, and exercise exhaustion without rollover. The real pinned
Intel image supplies the profile; device replies remain synthetic.

The [Linux legacy RX queue](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c#L116-L185)
publishes the write index in groups of eight. This implementation is
intentionally more limited: one finite, non-recycling INIT window.
It does not post register writes, enable TX, collect live NVM,
or change the physical boot trial. Safe device startup and the live
scheduler are still prerequisites for using this path on the ThinkPad.

## Lab 27: build a one-shot passive scan and a local network list

The pinned API-36 blob advertises UMAC scan request layout v7, scan
configuration v2, 52 channel slots, and the older probe tail. The
profile now takes those facts from the authenticated command-version
and API TLVs rather than guessing from the chipset name. The test
feeds the read-only NVM codec a complete synthetic extended board
profile, including a regulatory section split across two requests.

The scan codec intersects valid 20 MHz channels in the board data
with an accepted v3 firmware MCC response and the platform's independent
regulatory allowlist. An empty intersection, wrong firmware layout,
or missing approved runtime/calibration/configuration/radio state
produces no request. The generated payload sets forced passive, one
iteration and no directed SSIDs, probe templates or channel flags
that could select active probes. It emits the UMAC payload; a future
live caller still needs the matching wide header and an owned queue.
The profile capability flags alone grant neither RF nor DMA access.

A bounded local picker fixture accepts well-formed infrastructure
beacons only on planned channels, discards truncated or contradictory
frequency information, deduplicates BSSIDs and does not replace a
known SSID with a subsequent hidden observation. Only the matching
firmware scan UID can complete it. Cancelling clears the retained
results; no SSID/BSSID is exported. The eventual live caller must
validate the firmware RX envelope and FCS before passing a beacon to
this codec. Nothing in the field trial starts scanning yet.

Primary references: [Intel extended NVM/channel mapping](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c),
[MCC V3 response](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/nvm-reg.h),
[UMAC v7 payload and completion definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/scan.h),
and [Linux MVM scan setup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/scan.c).
No Linux component is being run or linked. This is host simulation
with the real firmware metadata, not a working ThinkPad build. Live
INIT, scheduler, calibration, runtime paging, scan configuration and
safe teardown still have to be proven before a physical scan.

## Lab 28: pass calibration and paging into runtime

A native scan needs the operational firmware, not just the part of
the image that first says ALIVE. The authenticated default-calibration
TLV contains distinct INIT and runtime flow/event masks. The pinned
image also advertises PHY configuration v1, antenna configuration
v1 and paging v1. The lab builds the INIT messages using the firmware
and board antenna intersection, accepts bounded PHY database records,
and seals them only after a matching configuration acknowledgement
and INIT-complete notification. The records are tied to the same
adapter and the original INIT generation. Stale acknowledgements,
conflicting records and incomplete channel groups cannot complete it.

The loader also extracts the genuine runtime paging data and CSS:
five 32 KiB data blocks and a separate CSS page, with seven used pages
in the last block. Before constructing the paging command it checks
the original file's pin, exact sections, DMA alignment and disjoint
CPU and bus ranges. Unused bytes in the CSS and last block are zero,
and tampering before publication fails. Nothing here maps DMA,
synchronizes pages or writes to the device; the owning driver must
verify this, keep all published pages resident and prove shutdown
before reclaiming them.

The integrated lab will not replay calibration until it has a fresh
runtime generation with verified INIT shutdown, runtime ALIVE,
radio permission and an accepted paging command. Replay order is
antenna configuration, general/non-channel records, channel groups,
then runtime PHY configuration. The passive scan codec is unavailable
until that last acknowledgement. Tests exercise the exact pinned
Intel firmware and synthetic replies. The real 8265 still has not
supplied these replies on the ThinkPad, and the physical boot trial
does not enable this path.

References: [Intel command layout](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/config.h),
[INIT and runtime sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c),
[PHY database handling](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-phy-db.c),
and [Intel paging loader](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/paging.c).
These are ABI references; no Linux runtime is linked.

## Lab 29: hardware-facing command register transport

The earlier host command and receive models did not implement the
hardware register sequence. The original Voramnia controller now
stages the legacy byte-count backing table, command ring base,
scheduler SRAM context and queue-0 pointers through an I/O interface.
It checks the firmware-reported scheduler address against the live
value, requires all transmit channels initially off and rechecks
exact pointer and activation readbacks. The scoped BAR adapter encodes
the legacy indirect peripheral and SRAM transactions, and refuses
writes outside these exact queue, FIFO, and context fields. Byte-count,
command and receive windows are disjoint. Only command FIFO/channel 7 is allowed
in this model; no normal data queue is armed.

The controller replenishes the finite INIT RX queue in groups of
eight, synchronizes descriptors before posting one validated
read-only NVM request and checks both the write and read pointers
before the next request. A write that may have reached the device
is never retried. On loss of health it attempts exact PCI bus-master
containment and leaves all memory quarantined. Normal close checks
both idle indications for the command channel, but does not certify
the full device is safe to free: RX, bus mastering and the rest of
the startup owner's shutdown still have to be verified.

The new fixture drives the register contract through seven NVM
responses using the same BAR adapter to model device registers, not
a direct call into the command parser. It also tests forbidden writes,
wrong SRAM windows, misplaced DMA windows, stale scheduler address,
an already-active data channel, changed scheduler enables, an
uncertain doorbell, invalid RX completion and an engine that does
not stop. It uses the exact pinned API-36 profile. This is still a
register simulation: the one-FIFO setup has not been proven on
the ThinkPad, and this adapter is deliberately not linked to the
physical trial EFI or given access to live BARs. The field image and recovery remain unchanged.

Hardware ABI references: [scheduler registers](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-prph.h),
[legacy Flow Handler configuration and idle bits](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-fh.h),
and [legacy command FIFO definitions](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwmreg.h).
No Linux or OpenBSD driver source is imported.

## Lab 30: one INIT session from firmware upload to board capabilities

The new INIT owner keeps the first eight receive buffers and the
same coherent descriptor ring from firmware startup through all
read-only NVM replies, instead of stitching together separately
initialized models. The upload still verifies the pinned Intel INIT
image and each exact completion ticket. Only a completed, valid INIT
ALIVE triggers a live scheduler-address read, and the two views of
the address must match within the approved device SRAM range before
starting the command queue. A one-shot lease covers the fresh RX,
staging, TX and byte-count windows. The windows must be disjoint in
both address spaces.

Waits check the caller's measured deadline before ringing and both
before and after accepting a response. The session bounds each reply
and the total number of receive polls, never resends an uncertain
doorbell, and requires both command-channel idle and whole-device
shutdown before releasing DMA memory. Lost ownership or an uncertain
command write quarantines the allocation. Unusable board data and
teardown failures never return a usable board profile. Raw NVM is
scrubbed; the result contains only local band, antenna and supported
channel information, not a MAC address or firmware dump.

Run `make test-8265-init-session IWL8265_FIRMWARE=/path/to/iwlwifi-8265-36.ucode`
with the unmodified vendor image. The model uses its actual INIT
sections and prior register fixture. It verifies 11 firmware chunks,
one ALIVE and seven NVM reads, plus 13 negative paths including
aliased DMA, missing/late replies, lost ownership, a posted but
unverifiable doorbell, and stuck shutdown. Device replies and board
data are synthetic. The current physical boot trial still stops
after ALIVE: the new session is not a flashable Wi-Fi update, and
does not implement calibration on the device, runtime scanning,
association, IP, or in-system updates.

## Lab 31: wire the guarded INIT session into the one-boot kernel

The command session now has a real Voramnia PCI/MMIO backend under the
additional `NATIVE_8265_COMMAND_LAB=1` build guard. It is not linked by
a normal build or by the previous INIT option alone. The boot allocator
claims one coherent extent below 4 GiB with distinct receive, upload,
Keep Warm, command-ring and byte-count windows. The private NVM scratch
is not part of that extent. The firmware descriptor, owned page tables
and live remapping policy must all agree; no setting is changed to force
DMA through. The initial doorbell still publishes only eight buffers.

Post-ALIVE, the backend checks the exact PCI function and command word,
the upstream path and error status, the remapping policy, the MAC lease,
and WB/UC mapping boundaries before providing the narrow command BAR
operations. An independent scheduler address must agree with ALIVE and
fit entirely in either device SRAM aperture, never in the gap. The
[8265 SRAM geometry](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/cfg/8000.c#L521-L532)
is an ABI reference, not linked driver code. The command phase has a
separate measured six-second overall limit and the existing per-reply
and poll caps. An untrusted path gets only exact PCI bus-master
containment and an attributable route restore, never further BAR
writes or any reclamation of the DMA lease.

The terminal display and offline QR distinguish confirmed board
settings, command timeout/failure, and unusable board data. A positive
result means the card's settings were validated and the hardware was
stopped; it is not network connectivity. QEMU verifies the kernel entry,
missing-card refusal and both genuine/tampered firmware paths, and
that the chooser still returns to byte-exact Trial 10. A register model
and host allocation fixtures cover the active code paths, not a physical
8265. This unsigned internal build is not an owner USB update. Actual
INIT calibration, normal firmware operation and the first passive scan
are still required before a meaningful network test.

## Lab 32: run INIT radio calibration on the same native command ring

The new `NATIVE_8265_CAL_LAB=1` mode requires the guarded command
lab. After the authenticated INIT image replies and cached board reads
succeed, the driver derives the allowable antenna chains from the
board and the firmware. It can then issue only the INIT antenna and
PHY configuration commands. The original implementation follows the
[API-36 command families](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/commands.h)
and the [PHY payload ABI](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/phy.h);
neither Linux nor BSD driver code is built or embedded.

The same descriptor queue accepts only an exact, empty command ACK
with the expected opcode, group and sequence. Calibration records
are unsolicited, and cannot retire a pending command. The receive
ring posts fresh pages while the PHY command is still pending or the
firmware is delivering calibration records, without ringing a second
TX doorbell. Either ordering of the PHY ACK and INIT completion is
allowed. Both are required, together with a complete calibration
record set and confirmed full DMA shutdown, before retaining records
in private RAM. Wrong ACKs, bad records, uncertain ownership and
shutdown failures discard the calibration. The measured six-second
command lease still applies; the PHY command and its asynchronous
records have a two-second window inside it. No retry can reuse an
ambiguous TX slot or RX page.

The register fixture uses the genuine pinned INIT image and modeled
board/firmware replies. It checks both completion orders, more
notifications than the first receive batches can hold, a stale ACK,
malformed progress and timeout, and refusal to keep results after
unverified full stop. The ordinary USB image remains unaffected. On
real hardware this is still an unsigned internal lab, not a Wi-Fi
release: a new runtime firmware epoch must replay the retained
records, then pass the regulatory and scan gates before the network
picker can see an access point.

## Lab 33: switch to regular Wi-Fi firmware after a confirmed INIT stop

The genuine API-36 regular image is not shaped like INIT. Its CPU1
uses four sections rather than five; CPU2 still uses four. The native
loader now enforces the correct counts for each image and uploads
ten regular-image chunks while keeping paging sections out of the
service-channel upload. A second, opt-in native owner starts only
after INIT has verified full DMA shutdown and released its lease.
It rechecks the exact adapter, gets a new command epoch, and reserves
an aligned low DMA extent for the regular receive/command queues
and the separate paging windows. An incomplete INIT stop never
permits the second owner to start.

The first command after a fresh regular ALIVE is the
[wide firmware-paging command](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/paging.c).
The payload references five aligned paging blocks and the separate
CSS page. The queue verifies its exact ACK before enabling antenna
and PHY database replay. Each staged command is checked again after
DMA synchronization. Sections include only sealed records from the
same adapter. Unknown ownership, wrong completion, late ACK, corrupt
paging bytes, or ambiguous shutdown never enables another command
or releases an uncertain DMA lease. In this internal lab,
the radio stops after replay. The USB is not a signed field release.

The receive side also has a host-tested decoder for the
[legacy PHY and MPDU frame layouts](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rx.h).
It correlates a fresh channel report with a non-aggregated frame,
checks its bounds, CRC and overrun status, and only then gives
accepted beacons to the local network list. It never logs network
names or uses them across scan epochs. This decoder is not yet wired
to the live command loop. Connecting firmware regulatory state,
scan configuration and the one-shot passive request is the remaining
bridge to a first list of nearby networks; network association and
IP are separate. Hardware startup and radio behavior remain untested
on the physical ThinkPad.

## Lab 34: drive a receive-only scan into the visible network list

The additional `NATIVE_8265_SURVEY_LAB=1` gate runs a single survey
from the already verified regular firmware queue. It requires the
explicit one-boot candidate, successful INIT and runtime calibration,
and the exact authenticated firmware. The narrow sequence enables
the existing command queue, asks the firmware for its current
regulatory state (not a country override), and intersects that map
with the board and a conservative listen-only policy for channels
1, 6 and 11. It adds a receive-only auxiliary station with every
transmit TID disabled and no data queue, configures the PHY context
and UMAC scan, then requests one passive v7 iteration without probe
templates, addresses of nearby stations, directed SSIDs, or a
normal transmit ring. The format references are Intel's
[regulatory command layout](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/nvm-reg.h)
and [UMAC scan layouts](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/scan.h);
no external driver implementation is linked.

Packed receive pages are processed in order. An acknowledged scan
and a matching completion UID are both required. Stale completions
do not stop the survey, and expired, malformed or unverified runs
discard the results. The list is displayed only after the card and
its PCIe and DMA resources stop safely. SSIDs never enter the QR,
serial log, or storage; the local view shows at most eight printable
names and preserves ASCII case. The regular USB EFI is unchanged.

The host fixture starts with the genuine Intel image, models the
firmware replies and supplies a fictional beacon. It reaches a
visible network name, tests completion in either order, and verifies
that unusable regulatory state, denied auxiliary setup, timeout,
bad receive data and failed shutdown cannot be presented as a
successful scan. A separate fixture draws the actual framebuffer.
OVMF checks the missing-card refusal and unchanged Trial 10 default.
The receive-only auxiliary station (no data queue) and the other
register exchanges are **not verified on a physical 8265**. The
reference drivers also set up transmit queues for their active scans;
this lab deliberately does not. This is not an internet connection:
credential entry, association, WPA keys, packet transmit/receive and
IP configuration are still separate work. No field image was signed
or published.

## Lab 35: identify the bridge check before startup

Lab 34 ran on the owner's ThinkPad and reported
`VORA-INIT6 T=34 P=10 D=01 L=19 A=04 R=01 C=00 X=00 F=00 E=00 H=00 J=4000000003`.
The upstream route was refused before any firmware transfer. The report
did not distinguish the cause. In Pop!_OS, this machine sees the approved
Intel Sunrise Point-LP port `8086:9d10` at `00:1c.0`, with downstream
bus 02 as both the secondary and subordinate bus. The only enumerated
device there is the Intel 8265 `8086:24fd` at `02:00.0` (rev 78).
Linux has memory decode and bridge bus mastering enabled and legacy
INTx disabled. This is evidence of the topology and the configured Linux
state, not of what the firmware hands off.

The additional `NATIVE_8265_ROUTE_DETAIL_LAB=1` mode runs the same route
classifier against live configuration space before resetting the card,
writing endpoint registers, reserving its DMA buffers, or changing
bridge forwarding. A refusal stays on the offline screen; the lab adds
the specific rule or the untrusted-topology category to the printed
report and the QR. In Lab 35 only, `X` at stage 19 with route code 3 is
a bounded reason, not a transfer substage. No hardware identifiers,
raw register bytes, or network names are added to the QR. The route
still has to pass again immediately before any forwarding write.
Existing forwarding is left as found. Enabling forwarding retains
the same single-device, interrupt, power, link, readback and restoration
requirements. No safety check is waived to make the hardware boot.

The host fixture uses the owner's bridge ID and bus geometry. It verifies
read-only inspection, matching refusal codes in the live gate, no
writes on a denial, approved existing forwarding without a write, and
the earlier verified open/restore behavior. The screen test exercises
a real Lab 35 terminal report. This does not establish what condition
failed on the physical ThinkPad or that a network can be joined.

## Lab 36: distinguish a fixed WLAN slot from a hot-plug slot

The owner's Lab 35 report was
`VORA-INIT6 T=35 P=10 D=01 L=19 A=04 R=01 C=00 X=11 F=00 E=00 H=00 J=0000000003`.
The first refusal is the root port reporting Slot Implemented while
its bridge bus-master bit is off. Lab 35's preflight refused without
starting the card. This reports a slot, not whether that slot supports
hot-plug or currently has any slot controls enabled. Those are separate
fields in the [PCI register layout](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L485-L595).

The additional `NATIVE_8265_FIXED_SLOT_LAB=1` mode only admits the
isolated, live `8086:9d10` rev f1 to `8086:24fd` rev 78 route at
`00:1c.0` to `02:00.0`. It also checks the identified PCIe root-port
capability, no Hot-Plug or Hot-Plug Surprise, no power/latch or
indicator mechanisms, no slot event enables or other mutating slot
control, and a present, fault-free slot. Historical presence/link
change status can be read without clearing it, but the snapshot must
stay unchanged. Existing PCI command, D0, interrupt, single-device,
link, DMA and fault gates still apply. The slot snapshot must match
before and after the existing bridge Command write and while the
route is in use. A changed snapshot prevents further normal use;
cleanup still checks exact identity and placement before restoring
the one owned bridge bit. No slot configuration, slot status, link
control, power control, firmware policy, or interrupt settings are
written. The regular USB build and Lab 35 behavior are unchanged.

The fixture proves the narrower rule admits a modeled eligible slot
and rejects real hot-plug, power/interlock, events, unreadable state,
absent devices, active faults, a different bridge revision, a shared
bus, and changed state. Status changes at or after the Command write
demonstrate refusal and restoration. Lab 36 still requires the physical
ThinkPad test. If it passes the gates it can attempt the already
implemented passive scan, but no Wi-Fi join or internet support is
part of this build.

## Lab 37: lease the boot-time PCIe legacy interrupt mask

The owner's Lab 36 screen reported
`VORA-INIT6 T=36 P=10 D=01 L=19 A=04 R=01 C=00 X=14 F=00 E=00 H=00 J=0000000003`.
The fixed slot passed its checks. The next refusal was a legacy interrupt
pin with its root-port Command mask unset. That report does not mean that
an interrupt was asserted. Pop!_OS had reported the mask set once Linux
configured the same port; the firmware boot configuration differs.
[PCI Command and Status fields](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L34-L65)
distinguish the mask from the asserted status, and a separate interrupt
pin field only advertises what the function supports.

The additional `NATIVE_8265_BRIDGE_IRQ_LAB=1` mode permits one exact
root-port Command mask on the already verified fixed slot. Preflight
requires correct topology and identity, unchanged slot and link, a quiet
root event/power/MSI state, the declared pin, inactive bridge and endpoint
bus mastering, and no asserted legacy interrupt. The live stage also
requires the endpoint's own mask and exact polling Command value. It sets
only the root mask, reads it back with these guards, then applies only the
bridge forwarding bit. Endpoint activation remains gated separately.
The stage never acknowledges PCI Status, changes slot controls, or masks
an interrupt controller. During use, route monitoring still verifies the
Command value, slot and link, and refuses newly enabled root events/MSI.

Normal shutdown restores bridge forwarding before unmasking. The bridge
mask can be restored only if endpoint shutdown was independently verified,
the exact PCI functions still inhabit the isolated route, and neither
function has an asserted interrupt. If this cannot be proved, the mask
remains set until power-off and the diagnostic reports uncertain shutdown.
The fail-after-write fixtures cover both half-transitions as well as
pending interrupts, an unmasked endpoint, active MSI, newly shared
topology, and refusal to unmask after uncertain shutdown. Lab 36 and
normal USB remain unaffected. Lab 37 still needs physical validation
and cannot join a network or provide an internet connection.

## Lab 38: stop and verify the receiver before writing its pointers

The owner reports the newest physical run stopped at `RX_POINTERS`
before any ring writes or bus mastering. No file, branch, tag, release,
issue or commit named Synapse and no full report text for that run is
present in the public repository or its history. The newest committed
physical reports remain Labs 35 and 36; both stopped at the route
preflight before any device write. The exact commit and build behind the
`RX_POINTERS` report therefore cannot be matched to this tree.

The RX prime path did not match either reference driver. Linux
`iwl_pcie_rx_hw_init` and OpenBSD `iwm_nic_rx_legacy_init` clear the
channel enable in RX_CONFIG and poll RX_STATUS for channel idle **before**
they replace the descriptor and status pointers. Voramnia instead
required RX_CONFIG to be disabled and the channel to be idle already,
and refused otherwise without writing RX_CONFIG. That condition can fail
on the new pre-BME prime path even though stopping the receiver would
succeed; it stops before any pointer register write, with no bus
mastering and no hardware fault.

The prime now writes RX_CONFIG=0 inside the held NIC access, requires a
readback with both enable bits clear, and polls for idle before writing
any pointer register. A stuck enable or a receiver that never becomes
idle still fails before any pointer write. The descriptor/status readback,
bus-mastering gate, DMA guards, route checks and Trial 10 recovery are
unchanged. Offline regressions cover an initially enabled receiver, a
stuck enable, a non-idle engine, and pointer write ordering; the link
model also checks the stop while bus mastering is off. The report is
`VORA-INIT6 T=38 ...`. Lab 38 still needs a physical ThinkPad test and
cannot join a network or provide an internet connection.

## Lab 39: continue past RX_POINTERS and name the first failing stage

Lab 39 is the next guarded candidate. It keeps the Lab 38 RX receiver-stop
fix and runs the existing ordered path: upstream route open, bus-mastering
and link arm, RX activation, firmware upload, ALIVE, INIT board commands and
calibration, regular firmware setup and calibration replay, and one passive
survey. A failure still returns immediately and runs the existing stop,
route restore and DMA-containment rules. No check, timeout, route rule or
bus-mastering gate is weakened. The earlier Lab 38 image and its SHA-256
remain unchanged for the owner's boot.

After ALIVE the transport state stayed at `WAIT_REPLY`, so command,
calibration, runtime and survey failures shared one stage value. Lab 39
adds a report-only stage mapping for these steps:
22 `INIT BOARD COMMANDS`, 23 `INIT RADIO CALIBRATION`, 24 `REGULAR
FIRMWARE`, and 25 `PASSIVE WI-FI SURVEY`. A failed regular ALIVE keeps
stage 13 `WAITING FOR ALIVE`, while a quarantined stop displays `SAFE
SHUTDOWN NOT VERIFIED`. The on-screen stage line and the decoded QR report
both name the build (`T=39`) and the exact first failing stage. Transport
state used by the guards is unchanged.

The new `NATIVE_8265_CONTINUE_LAB=1` build guard requires all earlier lab
flags. Offline tests cover every new stage mapping, the screen text, exact
T=39 QR strings, route refusal, upload and ALIVE failures, and the existing
init-session, link and survey fixtures. Lab 39 still needs a physical
ThinkPad test. It remains a scan-only lab and cannot join a network.

## Lab 40: local credentials and the guarded network join boundary

Lab 40 is the next isolated diagnostic (`NATIVE_8265_JOIN_LAB=1`, which
requires all earlier lab flags including `NATIVE_8265_CONTINUE_LAB=1`). It
adds a local PS/2 credential prompt before any card access: SSID 1..32 and
WPA2 passphrase 8..63 printable US characters are entered with a masked
length-only display. Escape cancels without touching the card; every
accept, cancel, error, timeout and shutdown destroys the stack copy. No
credential byte is drawn, logged, placed in the report or QR, or saved.
The screen shows only mask blocks, and a framebuffer test proves two
different secrets of equal length produce identical pixels.

After the existing INIT/runtime/passive survey and the full verified stop,
Lab 40 parses beacon RSN IEs for WPA2-PSK with CCMP group and pairwise
ciphers, matches the locally entered SSID in constant time, records the
matching BSSID/channel in private RAM, derives the WPA2 PMK with
PBKDF2-HMAC-SHA1 (4096 rounds), and wipes the temporary key. It then stops
at stage 27 `SURVEY NETWORK MATCH` or stage 28 `WPA2 JOIN HARDWARE GAP`
with result `JOIN_GAP`, or reports missing network / non-WPA2-PSK-CCMP.
The report keeps the existing 79-character format at `T=40`;
credential-only failures report stage 26 `LOCAL CREDENTIAL INPUT` without
any card activity. No association, EAPOL transmit, key install or data
queue write is issued on the ThinkPad by this lab.

Off-device, new host modules implement and test the complete protocol
path to the first real hardware unknown. `wifi_join.c` builds and checks
Open System auth, association request/response, EAPOL-Key messages 1-4
with PRF-384 PTK derivation, HMAC-SHA1 MIC verification, replay checks,
RFC 3394 AES-128 unwrap of the GTK KDE, and 802.11 data-frame wrappers.
`wifi_dhcp.c` implements DISCOVER/OFFER/REQUEST/ACK with NAK, server and
lease checks. `wifi_dns.c` implements a bounded compressed-name A query
and answer parser. `wifi_net.c` implements IPv4/UDP checksums and an
ICMP echo reachability exchange. Tests use deterministic real-layout
frames from `tools/gen_wifi_join_fixture.py` (synthetic SSID/passphrase
only) and an independent Python crypto generator, plus modeled DHCP, DNS
and ICMP servers. They cover success paths, wrong passphrase (expected
msg2 differs and msg3 MIC fails), bad MIC, replay, malformed/truncated KDE,
timeouts, malformed DHCP/DNS/IP replies, bad checksums, and key/credential
wipes. The modeled link wraps MSDUs without CCMP data encryption; real
hardware CCMP and the active-station/data-queue path are not implemented.

Exact first hardware gap: the 8265 firmware interface used so far is a
receive-only auxiliary station created by the passive survey. Active
station add/remove, authentication/association TX, key installation,
CCMP encryption and a data TX queue are not implemented or verified. A
future lab must add that firmware command and queue path, obtain a real
hardware transcript, and only then connect the already-tested host
protocol state machines. Lab 40 cannot connect to a network or provide
internet access. Lab 40 has not yet run on the ThinkPad; the preserved
Lab 39, Lab 38 and USB UPDATE 1 candidates remain untouched for the
owner's pending physical boot checks.

## Lab 41: guarded active-station join and data-queue path

Lab 41 is the next isolated diagnostic (`NATIVE_8265_ACTIVE_JOIN_LAB=1`,
which requires `NATIVE_8265_JOIN_LAB=1` and all earlier lab flags). It
reuses the existing runtime command epoch and the free 128 KiB stage
window after firmware upload. The stage window is bound as TX rings 4 and
5 plus 16 bounded frame buffers; no new DMA window or parallel command
system is introduced. The existing DMA guards, register whitelist and
Trial 10 recovery remain in place.

After the passive survey and local credential match, Lab 41 runs the
following bounded sequence on the still-live runtime queue:

1. MAC context add for the local station (queues 4/5, BSS station).
2. PHY context add for the matched channel and both antenna chains.
3. `ADD_STA` for the AP station with TIDs and queues 4/5 enabled.
4. SCD queue 5 configuration (management, TID 8, FIFO 3).
5. Open System authentication TX on queue 5 and auth response wait.
6. Association request TX on queue 5 and association response wait.
7. MAC context modify with the association ID.
8. EAPOL-Key message 1 wait and message 2 TX on queue 4 (unprotected).
9. EAPOL-Key message 3 wait, PTK install, GTK install, message 4 TX on
   queue 4 with CCMP/key-from-table selection.
10. SCD queue 4 configuration (data, TID 0, FIFO 1, aggregate).
11. DHCP DISCOVER/OFFER/REQUEST/ACK, DNS A query/answer, and ICMP echo
    request/reply through the same protected data queue.

The join transport is bounded to 16 TX frames and 256 ring slots per
queue. Every command, TX, wait and timeout step is checked against the
runtime budget. A failure stops at the exact stage and error; the join
state, keys and credentials are wiped before the existing verified
hardware close and memory release. The report keeps the 79-character
format at `T=41`; the `J` field is 10 hex digits: the first two are the
join step, the next two are the join error, and the remaining six are
zero. New link stage 29 is `ACTIVE STATION JOIN`; new results are
`JOIN_ACTIVE_DONE`, `JOIN_ACTIVE_FAILED`, `JOIN_ACTIVE_TIMEOUT` and
`JOIN_ACTIVE_REJECTED`. The screen shows the exact join stage and never
shows credential bytes.

Off-device tests cover command encoding for MAC/PHY/ADD_STA/SCD/key
commands, queue 5 and queue 4 TFD/TX_CMD ring writes, FIFO 1/3 enable and
verified close, realistic auth/assoc/EAPOL/DHCP/DNS/ICMP replies, wrong
passphrase and BAD_MIC rejection, auth and ADD_STA rejection, bounded
timeouts, and safe wipe/unwind. The active join has not run on a physical
ThinkPad; the real firmware reply formats, queue scheduling, key-table
indexing and CCMP behavior remain unverified until the owner boots this
candidate. The preserved Lab 38, Lab 39, Lab 40 and USB UPDATE 1
candidates remain untouched for the owner's pending physical boot checks.

## Lab 42: manual network update fetch

Lab 42 adds a manual-only network fetch after the Lab 41 join reaches the
ICMP reply. The owner enters local credentials, then sees a second local
prompt: `F` fetches and verifies a signed update after join; `ENTER` or
`ESC` joins only. Nothing is checked, downloaded or installed at boot.

The fetch reuses the existing `VORAUSB1` manifest, Ed25519 signature and
SHA-256 payload verifier in `src/signed_update.c`. It does not add a
parallel updater. The new `src/wifi_update.c` state machine performs three
bounded HTTP/1.1 GETs from the owner base URL (`manifest.bin`,
`manifest.sig`, `BOOTX64.EFI`) over the native 8265 data path. It uses the
existing DHCP lease and DNS resolver, a bounded TCP client, and the
existing `wifi_net` checksum code. At boot, `efi_update_url_load` reads an
optional one-line `VORAMNIA/UPDATE.URL` file into `boot_info.update_url`
(one optional final LF or CRLF, bounded to 255 URL characters). If the file
is absent, the compiled `UPDATE_URL=...` value is used. If the file is
present, it must be a valid lowercase `http://` base URL; malformed,
multi-line, CR-only, BOM, non-ASCII, embedded-NUL, query, fragment,
user-info, empty, oversized, directory, or unreadable values set
`WU_BAD_URL`, and lowercase `https://` sets `WU_HTTPS_UNSUPPORTED`; both are
refused honestly without a silent fallback. Store-open failures also refuse
instead of silently using the compiled fallback. Only lowercase `http://` is
accepted; lowercase `https://` is refused with `WU_HTTPS_UNSUPPORTED` because
no TLS stack is linked. All
3xx redirects are refused and no redirect host is followed. The URL is
read only. It never starts a fetch; the owner still presses **W**, enters
local credentials, and presses **F** to fetch. `Content-Length` is
mandatory; `Transfer-Encoding` and `Content-Encoding` are refused; the
payload is bounded to the existing 2 MiB signed-update limit. Timeouts and
retransmissions are bounded. An interrupted transfer retries the current
file a bounded number of times.

Before `ExitBootServices`, `boot.c` snapshots the trusted owner/factory
key material, factory marker, active and factory payloads, and the active
version directory from the booted USB volume. After `ExitBootServices`
the native path has no UEFI file system, so `src/native_update_store.c`
serves that snapshot and the incoming files from RAM and calls the
existing `signed_update_stage`. A successful package is staged in RAM
under the incoming SHA; the active boot file and factory copy are not
changed. Persistent USB staging after `ExitBootServices` is not available
in this lab and remains a limitation. The screen reports `RAM STAGE / NO
USB WRITE`.

The report keeps the 79-character `VORA-INIT6` format at `T=42`. The `J`
field is 10 hex digits: join stage, join error, update status, update
stage, emergency and route. The screen title is `VORAMNIA WIFI LAB 42`.
The update status and stage are shown without credentials, network names
or the URL.

Off-device tests use a real local loopback HTTP server and real
OpenSSL/VORAUSB1 fixtures built with `tools/thinkpad_usb.py`. The compiled
fetch state machine talks to the server through a small TCP bridge. The
tests cover a valid package staging, bad signature, bad hash, wrong
manifest size, wrong version, unsigned package, oversized payload,
redirect to an unexpected host, timeout, HTTPS refusal, bad URL, and an
interrupted payload transfer that retries and recovers. The existing
signed-update, image, report/QR and Lab 41 tests still pass. The Lab 42
candidate has not run on a physical ThinkPad; the real 8265 TCP/HTTP
behavior, DNS for the owner URL, and the post-join update path remain
unverified until the owner boots it. The preserved Lab 38, Lab 39, Lab 40,
Lab 41 and USB UPDATE 1 candidates remain untouched.

## Lab 43: persistent signed update install

Lab 43 closes the Lab 42 persistent-staging gap without adding a native USB
mass-storage driver. The boot menu shows **W** for the manual Wi-Fi signed
update. The menu timeout still boots the current build; no key, no network
fetch and no install. Selecting **W** returns `TRIAL_BOOT_NET_UPDATE` to
`boot.c`, which runs `efi_network_update_screen` after GOP, ACPI and the
memory map are ready and before `ExitBootServices`.

The screen asks for local Wi-Fi credentials and then an explicit **F**
fetch action. After those local actions, `native_preboot_update_run` in
`kernel.c` saves CR3, CR4, RFLAGS and the PCI config-address register,
disables interrupts, initializes `physmem` from a freshly read UEFI memory
map, builds temporary kernel page tables with the existing `paging()`
function, scans PCI, and calls the existing
`native_init_join_update_run`. It does not install the kernel IDT and calls
no UEFI boot service during the native run. When the run returns, it
restores CR3, CR4, the PCI config-address register and RFLAGS. The
firmware IDT and firmware paging are left in place for the later UEFI
writes. The existing DMA guards, `own_paging` requirement and precise
stage/error reporting are unchanged. A missing firmware blob is refused
before any credential prompt.

The fetch state machine's stage callback during the native run is
memory-only: it copies the manifest and signature and references the
static payload buffer. It returns `SU_STAGED` to complete the protected
fetch, but it does not call UEFI. After the card stops and firmware paging
and interrupts are restored, `efi_network_update_screen` writes
`VORAMNIA/INCOMING/manifest.bin`, `VORAMNIA/INCOMING/manifest.sig` and
`VORAMNIA/INCOMING/BOOTX64.EFI` to the UEFI store and calls the existing
`signed_update_stage`. That call performs the real Ed25519/SHA-256
verification and persistent `VORAMNIA/VERSIONS/<sha>/` write. If it
refuses, the report is corrected to `WU_VERIFY_REFUSED` or
`WU_STORE_ERROR` with the exact signed-update status. This ordering avoids
UEFI filesystem activity while the native DMA pages and kernel page tables
are active.

The report keeps the 79-character `VORA-INIT6` format at `T=43`. The `J`
field keeps the Lab 42 layout. The screen title is `VORAMNIA WIFI LAB 43`.
For a successful persistent stage the detail is `SIGNED PACKAGE STAGED ON
USB`; a refused stage shows the signed-update status. At boot the build
reads optional `VORAMNIA/UPDATE.URL` as the manual fetch base URL and uses
compiled `UPDATE_URL` only when the file is absent. A present lowercase
`https://` override is refused on manual **F** as `HTTPS NOT AVAILABLE -
REFUSED` (`J=0000050100`); a malformed, uppercase, directory, unreadable, or
oversized override is refused as `UPDATE URL INVALID - REFUSED`
(`J=0000040100`). Both refusals occur before credential entry or card access,
change no USB file, and never auto-fetch. Store-open failure also refuses
without fallback. `tools/omnivareth_update_server.py` is the Omnivareth-owned
local test update server and signed-package generator. It uses Python
standard library and repo signing code (`tools/thinkpad_usb.py`), creates
throwaway test keys, serves `manifest.bin`, `manifest.sig`, and `BOOTX64.EFI`
over plain HTTP on a chosen LAN address and port, prints the exact
`UPDATE.URL`, and never uses real owner keys. It validates the host and
255-character URL limit, rejects existing/symlinked `--out` paths, deletes
partial output and temporary keys on failure, rejects symlinked or
non-regular site files, and validates the manifest, payload hash/size and PE
header before serving. **A** then **Y**
calls the existing `signed_update_apply` to replace `EFI/BOOT/BOOTX64.EFI`;
**R** then **Y** calls the existing `signed_update_rollback` to restore the
factory Trial 10 copy; **ESC** returns without changing the active boot
file. The factory copy and `FACTORY.TXT` are never rewritten by stage or
apply. When apply or rollback changes the active file, the screen returns
1, `boot.c` prints `ACTIVE BOOT FILE CHANGED` and aborts this boot so the
owner powers off and boots the selected file. The post-`ExitBootServices`
path in Lab 43 is join-only and no longer offers the Lab 42 RAM-stage fetch,
so a RAM result cannot be mislabeled as USB.

The adversarial audit hardened the boot loader and server: non-NOT_FOUND
open errors and directory or unsupported `UPDATE.URL` entries set
`WU_BAD_URL` instead of silently falling back, and a store-open failure also
refuses. The local server rejects symlinked or non-regular site files and
parents, validates host/URL length and the full manifest/hash/size/PE
package before serving, never deletes an existing output path, and removes
partial output and temporary keys on failure. Tests cover CR-only, BOM,
non-ASCII, embedded-NUL, uppercase scheme, port and length boundaries,
directory/open-error entries, traversal and escaping, symlinks, oversized,
missing and tampered sites, concurrent requests, existing owner paths and
key cleanup.

Off-device tests now include `tests/test_usb_trial_menu.c` for the manual
menu gate (no key never selects **W**, **W** only selects the network
screen, **U** remains the local signed update, and no automatic update
screen call), `tests/test_uefi_signed_update.c` for valid `UPDATE.URL`
override, compiled fallback, malformed/oversized/`https://`/uppercase/
directory/open-error refusal with no fallback, and the manual-only screen
gate, `tests/test_iwl8265_persist_update_screen` for the T=43 report, exact
J field, QR payload, Lab 43 USB-stage detail and masked prompt privacy
(plus T=42 shared URL refusal report/detail text), and the extended
loopback HTTP test for persistent stage, explicit owner apply, factory
rollback, bad signature/hash refusal, interrupted fetch recovery,
server down, connection refused, timeout, slow and partial responses,
truncated manifest and signature, wrong payload size, bad SHA-256, wrong
PE, zero signature, bad version, missing `FW8265.BIN`, wrong firmware
size, USB full and write errors, read-only `UPDATE.URL`, corrupted or
partial staged files, repeated fetch and apply, and power loss between
stage and apply or between apply and reboot.
`tests/test_omnivareth_update_server.py` runs the real Omnivareth generator
and server subprocesses, then fetches, stages, applies, and restores the
package through the real compiled client path, and checks the adversarial
server/generator cases above. The failure audit split connection-reset and
truncated-response errors (`WU_TCP_FAILED` and `WU_BAD_RESPONSE`), mapped
staging no-space and I/O errors to `WU_STORE_ERROR`, preserved update
status and stage on a native transmit failure, and made `.OLD` cleanup
best-effort after committed activation. The existing
`signed_update_install.py` still covers torn stage and torn apply recovery,
free-space refusals, partial staged copies, factory integrity and Trial 10
recovery. The Lab 43 build and full `make ... test` suite pass off-device.
The OVMF gate passes all 15 scenarios, including valid `UPDATE.URL` boot,
compiled fallback without `UPDATE.URL`, `https://` refusal, malformed
refusal, oversized refusal, zero-signature refusal and wrong-firmware-size
refusal. The newest candidate is `lab43-8265-model-candidate`; both
`lab43-failure-audit-candidate`, `lab43-url-audit-candidate` and
`lab43-url-candidate` are superseded for physical URL tests. Pre-boot native
8265 hardware access on the real ThinkPad, the real UEFI USB writes, apply
and boot of the new build remain unverified until the owner boots the
candidate. The preserved Lab 38, Lab 39, Lab 40, Lab 41, Lab 42, existing
Lab 43 candidate folders and USB UPDATE 1 candidates remain untouched.

## Intel 8265 software model and host tests

`tests/iwl8265_model.h` and `tests/iwl8265_model.c` add a reusable, test-only
software model of the Intel 8265. No production source includes the model.
It models the PCI configuration space and `0x8086:0x24fd` identity, owner
command/BME transitions, BAR0 registers, PRPH/SCD windows, SRAM/DCCM/EXT
upload windows used by the pinned API-36 image, DMA address windows and
BME/DMAR guards, RX/TX descriptor rings, interrupt status/mask/clear, SW/hard
reset, RF-kill straps, command/reply and firmware ALIVE delivery, and DMA
containment. It is a software model: it does not prove physical ThinkPad
behavior.

`tests/test_iwl8265_model.c` runs the real host-compiled native driver sources
against the model. Coverage includes:

- PCI config and capability reads, owner command transitions
  `0x0002 -> 0x0402 -> 0x0406`, BAR/MMIO guards, PRPH/SCD windows, DMA mapping
  and DMAR identity/policy/containment guards.
- The exact earlier ThinkPad `RX_POINTERS` failure point: after stopping RX,
  descriptor, status, post and pointer writes must occur in the required
  order; the model checks the logged register sequence and real DMA ring
  values, rejects wrong order, stuck RX busy, bad RX/TX descriptors, and
  upload timeouts.
- SW/hard reset, RF-kill preflight, radio-blocked ALIVE, and interrupt
  assert/mask/clear behavior.
- Synthetic firmware ALIVE and NVM replies (seven NVM reads and board
  profile), command queue and join TX queues 4/5, injected RX MPDUs to
  `IWL_JOIN_DONE`, and dropped-reply abort containment.
- Optional pinned real firmware path:
  `./build/test_iwl8265_model /tmp/iwlwifi-8265-36.ucode` verifies the pinned
  API-36 image (2432528 bytes, SHA-256
  `1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56`),
  uploads all 11 INIT chunks into the modeled SRAM windows, checks each
  destination DMA copy, reaches ALIVE, verifies the RX page and clean
  shutdown, and requires zero model faults or guard failures.

The model exposed three production active-join bugs, now fixed:

1. `src/iwl8265_cmd_hw.c`: `iwl8265_cmd_hw_join_tx` checked stale
   `q->join_rd[qi]`; it now compares live `SCD_RD(qid)` with `slot`.
2. `src/iwl8265_command.c`: `command_rx_page` dispatched join pages during
   `IWL_CMD_PENDING`; it now runs `iwl8265_join_page` only in
   `IWL_CMD_CAL_WAIT`, so command ACKs use the generic runtime reply path.
3. `src/iwl8265_cmd_hw.c`: `iwl8265_cmd_hw_join_bind` now accepts
   `IWL_CMD_DONE` or `IWL_CMD_IDLE` (runtime_session's `command_join` leaves
   `IDLE`).

Model commands and results:
`make build/test_iwl8265_model && ./build/test_iwl8265_model` passes the
register map, exact RX_POINTERS stop/prime, DMA guards, synthetic firmware
ALIVE/NVM, join/TX/RX, timeout, bad descriptor, reset and RF-kill cases. The
optional pinned-firmware command above also passes to ALIVE and verified
shutdown. The full active-flag `make ... test` suite passes.

These results come from the host software model only. Still requiring a real
ThinkPad boot: physical PCIe link and DMA completion, real firmware ALIVE and
shutdown, the hardware RX_POINTERS stop/prime timing, RF-kill straps,
interrupt delivery, actual join/TX/RX with a real access point, and USB
writes/apply/boot of the candidate EFI. The rebuilt candidate
`lab43-8265-model-candidate` (existing candidate folders untouched) contains:

- `EFI/BOOT/BOOTX64.EFI` SHA-256:
  `a2768262fe515a3c428e711f985a40e4a55ce4cc1ad3a29d13b3e412049d1f83`
  (354816 bytes)
- `voramnia.img` SHA-256:
  `aaf6d3c95aa8694df44d4684a82b08b36b7872c7b4cb65098cb45e36f4d844ad`
  (69206016 bytes)
- `VORAMNIA/FW8265.BIN` SHA-256:
  `1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56`
  (2432528 bytes)

The new candidate layout has fresh throwaway test keys and both signed Trial
10 recovery and signed active version 11; see its `PHYSICAL-TEST.md` for the
manual test steps and `LAYOUT-INFO.txt` for checksums. Physical ThinkPad
results remain pending.
