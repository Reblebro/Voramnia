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
magic `VORASTG1`, uint32 format version `2` for new records, uint32 payload
length (maximum 2 MiB), and the 32-byte SHA-256 of the payload, followed by the
payload bytes. Format version `1` records predate the completion marker and
are still accepted as legacy records. The file must be exactly 48 + payload
length bytes. `persist_update.c` writes from the start of the path (a repeat
run overwrites, it never appends), reads the record back and compares it, and
refuses a short write, read-back mismatch, checksum mismatch, over-limit
length, truncated leftover, or invalid header with a distinct result and
text. Applying verifies the staged record before it replaces the incoming
target; on refusal the old target blob stays in place and the update is not
marked applied. `tests/test_persist_update.c` covers the good write/read-back,
short write, corrupted middle byte, over-limit length, truncated leftover,
second run, read-back mismatch, and failed target write cases. Real UEFI USB
writes still remain unverified on hardware.

The apply path is crash-safe. Before touching the target, it copies the
current valid target payload to `VORAMNIA/STAGING/PREV.BIN` with its own
48-byte length and SHA-256 header, reads the backup back, and refuses to
continue if that copy cannot be verified. It writes the new target record to
`target_path + ".TMP"`, verifies the write, renames the temp record over the
target only after the write verifies, and verifies the target again. Only
after that read-back verify does it write the completion marker. A clean
apply leaves no temp file.

### Completion marker

Path: `VORAMNIA/STAGING/APPLIED.MKR`. Size: 44 bytes, little-endian:

- Bytes `0..7`: magic `VORAMRK1`.
- Bytes `8..11`: uint32 marker format version `1`.
- Bytes `12..43`: the 32-byte SHA-256 of the target payload.

The marker is written only after the new target passes its read-back verify
and the marker itself is read back and verified. A partial, torn, or
mismatched marker counts as no marker. `persist_update_boot` verifies the
target record at boot. If the target is missing or bad and `PREV.BIN`
verifies, boot restores the backup through a verified temp record and rename,
writes a marker for the restored target, and returns `PU_RESTORED_PREV`; if
the backup is also bad, it returns `PU_NO_BACKUP` and leaves the target
untouched. If the target is a version `2` record with a matching marker,
boot returns `PU_OK` and removes `PREV.BIN` while keeping the marker. A valid
version `2` target with no marker, a partial marker, or a marker whose
checksum does not match the target restores `PREV.BIN` with
`PU_RESTORED_PREV`. A restored target gets its own verified marker, so the
next boot returns `PU_OK` and does not restore again.

Old records are told apart by the record header format version at bytes
`8..11`: legacy version `1` records were written before this change and are
treated as finished without requiring a marker; new version `2` records
require the matching `APPLIED.MKR` marker. A legacy version `1` target boots
normally with `PU_OK` and removes `PREV.BIN`.

### Owner rollback request

Path: `VORAMNIA/STAGING/ROLLBACK.REQ`. Size: 48 bytes, little-endian:

- Bytes `0..7`: magic `VORARBQ1`.
- Bytes `8..11`: uint32 request header version `2`.
- Bytes `12..15`: uint32 record format version named by the request `2`.
- Bytes `16..47`: the 32-byte SHA-256 of the `PREV.BIN` payload the request
  expects to restore.

At boot, a valid request restores the verified `PREV.BIN` payload through a
verified temp record and rename, deletes the request and old marker, writes a
verified marker for the restored target, and returns `PU_ROLLED_BACK`.
`PREV.BIN` stays after that boot; the next boot sees the matching marker,
returns `PU_OK`, and removes `PREV.BIN`. A later request then has no backup.

Refusal codes and rules:

- `PU_ROLLBACK_NO_BACKUP`: `PREV.BIN` is absent. No backup was changed.
- `PU_ROLLBACK_BACKUP_MISMATCH`: `PREV.BIN` is invalid or its payload SHA-256
  does not match the request.
- `PU_ROLLBACK_BAD_REQUEST`: the request is malformed, torn, or not a supported
  request version/header.
- `PU_ROLLBACK_OLD_FORMAT`: the request header version is older than the record
  format version it names.
- `PU_ROLLBACK_CURRENT`: the request names the payload already in the current
  valid target; rollback does not run.

A refused request leaves the target, backup, and marker untouched and is
removed after boot reports the refusal, so the same request does not repeat.
An unreadable request returns `PU_IO_ERROR` and stays in place. A request with
no backup reports `PU_ROLLBACK_NO_BACKUP` before the current-target check.

### Boot log

Path: `VORAMNIA/STAGING/BOOT.LOG`. The file is a fixed ring of **8 slots of
512 bytes each**, with a hard file size cap of **4096 bytes** (it keeps the
last 8 boots). It is written once for every `persist_update_boot` outcome that
can report a status, including `PU_OK`, `PU_RESTORED_PREV`, `PU_NO_BACKUP`,
`PU_ROLLED_BACK`, and all rollback refusal codes. Each slot is little-endian:

- Bytes `0..7`: magic `VORABLG1`.
- Bytes `8..11`: uint32 slot format version `1`.
- Bytes `12..15`: uint32 sequence number, starting at `1` and increasing by
  one per boot log write.
- Bytes `16..19`: uint32 reported `persist_update_status` code.
- Bytes `20..27`: first 8 bytes of the payload SHA-256. This is the SHA-256
  of the valid target payload that boot ends with; if the target record does
  not verify, these 8 bytes are zero.
- Bytes `28..31`: FNV-1a 32-bit checksum over all 512 bytes of the slot with
  bytes `28..31` treated as zero.
- Bytes `32..511`: zero padding.

The next sequence number is one more than the largest valid sequence already
in the file. The new slot is written at index `(sequence - 1) % 8`; other
existing slots are preserved. A boot write replaces only its own slot (the
oldest slot after wrap), so a good record from the same boot log update is
never rewritten. The complete 4096-byte image is written to
`VORAMNIA/STAGING/BOOT.LOG.TMP` and then renamed to `BOOT.LOG`, so a torn temp
write leaves the previous log intact. The log file is always exactly 4096
bytes and never grows past that cap; an existing oversized or corrupt file is
replaced with a fresh 4096-byte image.

`persist_update_boot_log_read` scans all complete 512-byte slots, skips slots
with bad magic, version, code, zero sequence, or checksum, skips a partial
trailing slot, and returns the valid entries sorted oldest to newest by
sequence number. A bad or torn slot never hides older good slots, and reading
never writes or deletes anything. `persist_update_boot_log_dump` uses that
read function only and emits one line per kept slot, oldest to newest, in the
form `seq=<n> code=<PU_NAME> hash=<16 hex digits>`, or
`BOOT.LOG: no valid slots` when none are valid. The emit callback keeps the
routine usable both in tests and in a manual host run without adding stdio to
the freestanding update code.

`tests/test_persist_update.c` adds the earlier five crash-safe cases, marker
tests (marker written only after target read-back verify, missing marker
restores `PREV`, torn marker restores `PREV`, old format record boots
normally, marker with wrong target checksum restores `PREV`, no double restore
on the next boot), rollback tests (good rollback, no backup, wrong checksum,
torn request, request older than the named record format, request naming the
current target, rollback then next boot `PU_OK`, and rollback after a
rolled-back boot with no backup left), and boot log tests: first boot writes
one slot, three boots keep three slots in order, ring wrap keeps the newest
and drops the oldest, torn slot skipped, partial trailing slot skipped, log
full of garbage reads cleanly, log never grows past its cap, dump prints slots
oldest to newest without changing state, failed apply logs `PU_NO_BACKUP`
without touching the target, and rollback/refusal codes are logged.

The Lab 43 network update screen calls boot recovery at entry and prints a
distinct line when it restores `PREV.BIN`, completes a rollback request, or
refuses a rollback request.

`tests/test_persist_update_faults.c` is a test-only fault-injection harness
using a fake filesystem and the production `persist_update` functions. It
injects backup short write and bad checksum, temp payload short write, failed
rename, post-rename read-back checksum failure, transient read-back I/O error,
partway marker write, corrupt target with corrupt backup (`PU_NO_BACKUP`), and
power cuts partway through each write and at each step boundary: after backup
write before read-back verify, after backup before payload, after temp write
before read-back verify, after temp verify before rename, after rename before
verify (with both intact new record and torn target), after restore rename
before the restore marker and test-only boot checkpoint, and partway through
or before restore rename. Every case asserts boot ends in one of: old target
unchanged with `PU_OK`, `PREV.BIN` restored with `PU_RESTORED_PREV`, or
`PU_NO_BACKUP` with corrupt target bytes untouched.

Still unverified on real hardware: physical PCIe link and DMA completion,
real firmware ALIVE and shutdown, hardware RX_POINTERS timing, RF-kill
straps, interrupt delivery, actual join/TX/RX with an access point, real UEFI
USB writes, apply, and boot.
