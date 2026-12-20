# Intel 8265 model handoff

Verified implementation commit:
`9fe6cf4692d90f68b38f55de6c0036081210e90f3c34523935db3ff1671e955c`
(`9fe6cf4`) on branch `worker8/thinkpad-wifi-rx-pointers`. This handoff note
is the next commit on that branch.

## Candidate

Path:
`/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/lab43-8265-model-candidate`

- `EFI/BOOT/BOOTX64.EFI`: SHA-256
  `a2768262fe515a3c428e711f985a40e4a55ce4cc1ad3a29d13b3e412049d1f83`,
  354816 bytes.
- `voramnia.img`: SHA-256
  `aaf6d3c95aa8694df44d4684a82b08b36b7872c7b4cb65098cb45e36f4d844ad`,
  69206016 bytes.
- `VORAMNIA/FW8265.BIN`: expected SHA-256
  `1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56`,
  2432528 bytes. The pinned Intel API-36 image was downloaded and matched
  this hash. The candidate stores the expected hash; copy the firmware file
  to the USB from the pinned download.
- `SHA256SUMS` verified: every candidate and base-layout file passed.
- Existing `lab43-failure-audit-candidate` was unchanged and its
  `SHA256SUMS` also passed: EFI `5737aa24...`, image `28295493...`.

## Verification results

A fresh clone of `worker8/thinkpad-wifi-rx-pointers` from origin at
`9fe6cf4` was used. The full Lab 43 build flags were used (`USB_TRIAL=1`,
`SIGNED_USB_UPDATE=1`, all native 8265 lab flags through
`NATIVE_8265_ACTIVE_JOIN_LAB=1`, `NATIVE_8265_NET_UPDATE_LAB=1`, and
`NATIVE_8265_PERSIST_UPDATE_LAB=1`).

- `make ... test`: passed, exit status 0.
- `make build/test_iwl8265_model && ./build/test_iwl8265_model`: passed the
  register map, exact RX_POINTERS stop/prime, DMA guards, synthetic firmware
  ALIVE/NVM, join/TX/RX, timeout, bad descriptor, reset and RF kill cases.
- `./build/test_iwl8265_model /tmp/iwlwifi-8265-36.ucode`: passed pinned
  firmware upload of all 11 chunks to ALIVE and verified shutdown.
- Rebuilt `build/EFI/BOOT/BOOTX64.EFI` and `build/voramnia.img` matched the
  candidate hashes above exactly. The temporary clone and firmware were
  removed.
- Earlier on this candidate, the OVMF Lab 43 gate passed all 15 scenarios.
- DMA/DMAR guards, signed update flow, apply/rollback, and factory Trial 10
  recovery passed their host tests.
- No production source includes the test-only model. `iwl8265_model.h` and
  `iwl8265_model.c` are used only by `tests/test_iwl8265_model.c` and the
  `build/test_iwl8265_model` Makefile target.

## Physical ThinkPad steps

Full steps are in `docs/THINKPAD-LAB43-PHYSICAL-TEST.md` and the candidate
`PHYSICAL-TEST.md`. Use one dedicated spare USB drive. Never write to the
internal disk or the managed Trial 10 recovery USB.

1. Generate a fresh test update kit on the laptop with the local server tool:

   ```sh
   CAND=/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/lab43-8265-model-candidate
   SERVER_IP=192.168.1.50  # replace with the server LAN IPv4 address
   python3 Voramnia/tools/omnivareth_update_server.py generate \
     --base-layout "$CAND/USB-LAYOUT/VORAMNIA" \
     --payload "$CAND/EFI/BOOT/BOOTX64.EFI" \
     --version 12 --host "$SERVER_IP" --port 8080 \
     --out /tmp/vora-fetch-kit
   ```

2. Write `$CAND/voramnia.img` to the spare USB. Copy
   `/tmp/vora-fetch-kit/layout/VORAMNIA`, `UPDATE.URL`, and the pinned
   `FW8265.BIN` to the spare USB. Check EFI, firmware and URL hashes before
   unmounting.
3. Start the test server on another LAN device. Boot the spare USB on the
   ThinkPad with F12. Press **W**, enter the local Wi-Fi credentials, then
   press **F** twice.
4. Record the `VORA-INIT6 T=43` report and check the join/fetch/stage detail.
   If the screen reports `DMA QUARANTINE` or `DMA STOP UNCERTAIN`, power off.
5. Test **A** then **Y** to apply the staged version 12 package. Power off,
   boot the USB again, and check `ACTIVE 12 FACTORY 10`. Test **R** then
   **Y** to restore the signed Trial 10 copy.

## Open questions for the owner

- Regular-firmware ALIVE with the radio blocked: the integrated INIT path
  now maps a verified radio-blocked ALIVE to `IWL_INIT_RADIO_BLOCKED` /
  `IWL_BOOT_RX_RADIO_BLOCKED` ("FIRMWARE REPLY - RADIO BLOCKED"). The runtime
  path has no distinct result and still maps it to `IWL_RT_ALIVE` /
  `IWL_BOOT_RT_NO_ALIVE` ("8265 REGULAR FIRMWARE NO REPLY"). Should the
  runtime path get its own result/text, or stay generic?
- DHCP NAK and DNS NXDOMAIN/bad replies are both mapped to
  `IWL_JOIN_ERR_BAD_FRAME` and `WPA2 JOIN REJECTED` at `JOIN DHCP WAIT` /
  `JOIN DNS WAIT`. Should these get distinct error codes and texts instead of
  the existing `BAD_FRAME` path?
- Join auth/assoc/EAPOL, DHCP, DNS, ICMP, update DNS and update TCP use a
  fixed 4 retries (5 sends); update TCP RST uses 4 restarts (5 SYNs). Is that
  fixed retry policy the intended behavior for every path?

## Persistent update staging format

The software persistent fetch path now stages the downloaded payload at
`VORAMNIA/STAGING/BOOTX64.EFI.PST` with a 48-byte little-endian header:
magic `VORASTG1`, uint32 format version `1`, uint32 payload length (maximum
2 MiB), and the 32-byte SHA-256 of the payload, followed by the payload bytes.
The file must be exactly 48 + payload length bytes. `persist_update.c` writes
from the start of the path (a repeat run overwrites, it never appends), reads
the record back and compares it, and refuses a short write, read-back mismatch,
checksum mismatch, over-limit length, truncated leftover, or invalid header with
a distinct result and text. Applying verifies the staged record before it
replaces the incoming target; on refusal the old target blob stays in place and
the update is not marked applied. `tests/test_persist_update.c` covers the good
write/read-back, short write, corrupted middle byte, over-limit length,
truncated leftover, second run, read-back mismatch, and failed target write
cases. Real UEFI USB writes still remain unverified on hardware.

The apply path is now crash-safe. Before touching the target, it copies the
current valid target payload to `VORAMNIA/STAGING/PREV.BIN` with its own
48-byte length and SHA-256 header, reads the backup back, and refuses to
continue if that copy cannot be verified. It writes the new target record to
`target_path + ".TMP"`, verifies the write, and renames the temp record over
the target only after the write verifies. A clean apply leaves no temp file.
`persist_update_boot` verifies the target record at boot: if the target is
missing or bad and `PREV.BIN` verifies, boot restores the backup through a
verified temp record and rename and returns `PU_RESTORED_PREV`; if the backup
is also bad, it returns `PU_NO_BACKUP` and leaves the target untouched.
`PREV.BIN` is deleted only when the target record verifies clean on a later
boot. The Lab 43 network update screen calls boot recovery at entry and prints
a distinct line when it restores `PREV.BIN`. `tests/test_persist_update.c` adds
five crash-safe cases: interrupted apply before rename, target corruption
restoring `PREV.BIN` with `PU_RESTORED_PREV`, target and backup corruption
reporting `PU_NO_BACKUP` without touching the target, a second apply over a
restored target replacing one backup record, and a verified backup followed by
a new payload checksum failure that changes neither target nor backup.

`tests/test_persist_update_faults.c` is a test-only fault-injection harness
using a fake filesystem and the production `persist_update` functions. It
injects backup short write and bad checksum, temp payload short write, failed
rename, post-rename read-back checksum failure, transient read-back I/O error,
corrupt target with corrupt backup (`PU_NO_BACKUP`), and power cuts partway
through each write and at each step boundary: after backup write before
read-back verify, after backup before payload, after temp write before
read-back verify, after temp verify before rename, after rename before verify
(with both intact new record and torn target), after restore rename before the
test-only completion marker, and partway through or before restore rename.
Every case asserts boot handles the state: old target unchanged with `PU_OK`,
`PREV.BIN` restored with `PU_RESTORED_PREV`, `PU_NO_BACKUP` with corrupt target
bytes untouched, or a clean boot verification of the new target with `PU_OK`
for the post-rename-before-verify window. No production behavior changed.

Still unverified on real hardware: physical PCIe link and DMA completion,
real firmware ALIVE and shutdown, hardware RX_POINTERS timing, RF-kill
straps, interrupt delivery, actual join/TX/RX with an access point, real UEFI
USB writes, apply, and boot.
