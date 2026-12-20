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
`target_path + ".TMP"`, flushes and verifies the write, renames the temp record
over the target only after the write verifies, and verifies the target again.
Only after that read-back verify does it write and flush the completion marker
and read the marker back. The durable order is therefore: target record
renamed and flushed, then `APPLIED.MKR` written and flushed, then any boot
report. `BOOT.RPT` is written after the boot log slot and can report `PU_OK`
only when the target record and its matching marker are already durable. A
report that says an applied update exists therefore cannot appear before the
applied record. A clean apply leaves no temp file.

### Completion marker

Path: `VORAMNIA/STAGING/APPLIED.MKR`. Size: 44 bytes, little-endian:

- Bytes `0..7`: magic `VORAMRK1`.
- Bytes `8..11`: uint32 marker format version `1`.
- Bytes `12..43`: the 32-byte SHA-256 of the target payload.

The marker is written only after the new target passes its read-back verify
and the marker itself is read back and verified. A partial or torn marker
counts as no marker. `persist_update_boot` verifies the target record at boot.
If the target is a version `2` record with a matching marker, boot returns
`PU_OK` and removes `PREV.BIN` while keeping the marker. A valid version `2`
target with no valid marker (absent, partial, or torn) is an unfinished apply:
if `PREV.BIN` verifies, boot restores the backup through a verified temp record
and rename, writes a marker for the restored target, and returns
`PU_RESTORED_PREV`; if the backup is also bad, it returns `PU_NO_BACKUP` and
leaves the target untouched. A restored target gets its own verified marker,
so the next boot returns `PU_OK` and does not restore again.

A valid marker that disagrees with the actual target (missing target, invalid
target, or different payload hash) is a cross-record mismatch and is never
treated as permission to restore. The same applies to a legacy version `1`
target with a marker present. Those cases return `PU_STATE_MISMATCH`; see
"Cross-record consistency check" below.

Old records are told apart by the record header format version at bytes
`8..11` (the ledger version): legacy version `1` records were written before
this change and are treated as finished without requiring a marker; new
version `2` records require the matching `APPLIED.MKR` marker. A legacy
version `1` target with no marker boots normally with `PU_OK` and removes
`PREV.BIN`. A legacy version `1` target with a marker present is a mismatch.

### Cross-record consistency check

Before any apply, restore, or rollback decision, `persist_update_boot_report`
(and `persist_update_boot`, which wraps it) runs one consistency check over the
staging records. The check only reads. On a disagreement it returns
`PU_STATE_MISMATCH`, reports `selfcheck=PU_STATE_MISMATCH`, skips the staging
self-check, and does not apply, restore, roll back, or delete any staging
record. The target, marker, `PREV.BIN`, `BOOTX64.EFI.PST`, and `ROLLBACK.REQ`
stay byte-for-byte as they were. Boot still writes its final `BOOT.LOG` slot
with the mismatch detail and rewrites `BOOT.RPT` with the detail line.

Check order and what each disagreement means:

1. `APPLIED.MKR` payload SHA against the actual target payload hash. A valid
   marker with a missing target is `mismatch=APPLIED.MKR stale (target
   missing)`; with an invalid target it is `mismatch=APPLIED.MKR stale (target
   invalid)`; with a different target hash it is `mismatch=APPLIED.MKR stale
   (target hash differs)`. These are mismatches, not a restore. A target that
   is missing but has a marker that says applied is therefore a mismatch, and
   the stale record is `APPLIED.MKR`.
2. `BOOTX64.EFI.PST` payload SHA against the actual staged payload hash. A
   parseable staging record whose stored SHA-256 differs from the hash of its
   payload bytes is `mismatch=BOOTX64.EFI.PST stale (payload hash differs)`;
   boot does not apply or remove it. A missing or malformed `.PST` is left to
   the existing self-check unexpected-file handling.
3. `ROLLBACK.REQ` payload SHA against the target hash it names. A request that
   matches the verified `PREV.BIN` payload hash passes. A missing, malformed,
   current-target, or stale request for an older SHA is not a mismatch: it
   stays the existing rollback refusal code (`PU_ROLLBACK_NO_BACKUP`,
   `PU_ROLLBACK_BAD_REQUEST`, `PU_ROLLBACK_CURRENT`, or
   `PU_ROLLBACK_BACKUP_MISMATCH`) and the self-check removes it as before. A
   request whose named hash matches the `PREV.BIN` header but not its actual
   payload hash is `mismatch=PREV.BIN stale (payload hash differs)`.
4. Record format version (the ledger version) against marker presence. A valid
   legacy version `1` target with `APPLIED.MKR` present is
   `mismatch=APPLIED.MKR stale (target version 1)`. A version `2` target with a
   matching marker passes. A version `2` target with no valid marker is the
   existing unfinished apply path (restore `PREV.BIN`), not a mismatch.

The exact mismatch message format is one ASCII line:

```text
mismatch=<record> stale (<reason>)
```

`<record>` is the stale record name (`APPLIED.MKR`, `BOOTX64.EFI.PST`, or
`PREV.BIN`). `<reason>` is one of `target missing`, `target invalid`,
`target hash differs`, `target version 1`, or `payload hash differs`.
`BOOT.LOG` stores this message in the mismatch slot detail bytes and
`BOOT.RPT` prints it once after `selfcheck=`.

### Unwritable staging storage

Two status codes cover a full or read-only staging store. Each has a one-line
meaning:

- `PU_NO_SPACE`: The update store is full; boot stops before replacing the current target and names the file that ran out in `no-space=<path>`.
- `PU_STAGING_READ_ONLY`: The staging folder is read-only; boot reports it once, changes nothing, and still boots the current target.

The optional `store_state` and `io_failure_reason` callbacks at the end of
`struct signed_update_io` report `0` (writable/unknown), `1` (full), or `2`
(read-only). The UEFI store maps `EFI_VOLUME_FULL` to full and
`EFI_WRITE_PROTECTED`/`EFI_ACCESS_DENIED` to read-only; host and fault fakes
leave the callbacks null and keep their previous behavior.

A write sequence that needs more space than `free_bytes` reports stops with
`PU_NO_SPACE` before it replaces the target or writes the temp record. The
failing path is carried to the boot report and printed once as
`no-space=<path>` after `selfcheck=` and before `history=`. A target rename
failure, a temp-record failure, and a marker reservation failure therefore
name `VORAMNIA/INCOMING/BOOTX64.EFI`, `VORAMNIA/INCOMING/BOOTX64.EFI.TMP`,
or `VORAMNIA/STAGING/APPLIED.MKR` respectively. The current target stays
byte-identical, `PREV.BIN` stays intact, and the boot log records
`PU_NO_SPACE` with the target hash. Direct `persist_update_apply` and
`persist_update_write` also return `PU_NO_SPACE` when a write is classified
full.

When `store_state` reports the staging folder read-only, or a write returns
`PU_STAGING_READ_ONLY`, boot performs no write, delete, or rename, leaves
`BOOT.LOG` and `BOOT.RPT` byte-for-byte unchanged, verifies the current target,
returns `PU_STAGING_READ_ONLY` once, and sets the self-check out code to the
same value. The Lab 43 screen prints `STAGING READ-ONLY - CURRENT TARGET
UNCHANGED.` and the `STAGING SELF-CHECK: PU_STAGING_READ_ONLY` line once. A
read-only folder cannot rewrite `BOOT.RPT`, so the persistent report file is
left unchanged rather than falsified.

If a target already renamed into place but its `APPLIED.MKR` write fails, the
target is valid but unmarked and `PREV.BIN` remains. The next boot detects the
unmarked version 2 target, restores `PREV.BIN` through the verified temp
record and rename, writes the restored marker, and reports `PU_RESTORED_PREV`.
A forced marker write failure proves this path without needing a full store.

When `BOOT.RPT` cannot be written or renamed, boot still returns the same
success status, removes the report temp file when possible, leaves the old
report unchanged, and appends `report=BOOT.RPT write failed` to the detail
bytes of its final `BOOT.LOG` status slot. The applied target and marker stay
correct on disk; no boot record or update state is lost because the report
failed.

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

A refused request leaves the target, backup, and marker untouched. A stale
request for an older SHA is not a cross-record mismatch; it keeps its refusal
code and the boot staging self-check removes it, so the same request does not
repeat. An unreadable request returns `PU_IO_ERROR` and stays in place. A
request with no backup reports `PU_ROLLBACK_NO_BACKUP` before the
current-target check.

### Staging self-check

After the boot apply/restore/rollback decisions, boot runs one self-check over
`VORAMNIA/STAGING/` before it appends the final boot status slot. The storage
interface adds a `list_dir` callback at the end of `struct signed_update_io`:
the UEFI store reads directory entries through `EFI_FILE_PROTOCOL`, and host
and fault-test fakes enumerate their fake filesystem. `persist_update_boot_report`
returns the boot status and an out self-check code; `persist_update_boot` wraps
it, and `persist_update_staging_selfcheck` runs the same check directly.

While cross-record consistency returns `PU_STATE_MISMATCH`, boot does not run
this self-check, and `persist_update_staging_selfcheck` returns
`PU_STATE_MISMATCH` without removing anything. The mismatch boot report shows
`selfcheck=PU_STATE_MISMATCH`. Otherwise the check removes files in this fixed
order, and each later removal runs only when every earlier step succeeded:

1. Direct staging files whose name ends in `.TMP` are removed. A delete
   failure logs `PU_SC_DELETE_FAILED` and stops all later cleanup steps.
2. A `ROLLBACK.REQ` refused by this boot's rollback step is removed. A valid
   request the boot used is already removed by the rollback step; a request
   left without a boot refusal is treated as unexpected and left alone.
3. A valid `BOOTX64.EFI.PST` staging record is removed only when the target
   verifies and its completion marker matches the target payload hash. If the
   target is unverified or its marker does not match, the record stays. A
   malformed `.PST` is logged as unexpected and left alone; a valid pending
   `.PST` that is not orphaned also stays.
4. `PREV.BIN` is removed only when the target verifies as current and complete
   (legacy version 1, or version 2 with a matching marker) and this boot did
   not use or protect it. If the target is unverified or incomplete it is kept
   and logged as `PU_SC_KEPT_PREV_UNVERIFIED`. If this boot restored or rolled
   back to `PREV.BIN`, or refused a rollback request while keeping the backup
   unchanged, it is kept and logged as `PU_SC_KEPT_PREV_IN_USE`.

Every direct file in the staging directory that is not one of the known
records is left alone and logged as `PU_SC_UNEXPECTED_FILE` with slot detail
`unexpected=<name>`. `BOOT.RPT` prints `unexpected=<name>` for the first
unexpected name. The known files
include `BOOT.LOG`, `BOOT.RPT`, `BOOT.RPT.OLD` and rotated copies
`BOOT.RPT.OLD.1` through `BOOT.RPT.OLD.8`, `APPLIED.MKR`, `PREV.BIN`,
`ROLLBACK.REQ`, and `BOOTX64.EFI.PST`. The leading `.TMP` cleanup removes only
`.TMP` names; unexpected files are not deleted. A directory scan failure logs
`PU_SC_SCAN_FAILED` and removes nothing.
Summary code priority is scan failure, delete failure, unexpected file, then
the last removal or refusal code, with `PU_SC_CLEAN` when nothing was found.

Self-check codes are appended after `PU_ROLLBACK_CURRENT`:

- `PU_SC_CLEAN`: staging had nothing to remove or report.
- `PU_SC_REMOVED_TMP`: one or more leftover `.TMP` files were removed.
- `PU_SC_REMOVED_REQUEST`: the refused rollback request was removed.
- `PU_SC_REMOVED_ORPHAN_PST`: the orphaned `.PST` record was removed.
- `PU_SC_REMOVED_PREV`: the unneeded `PREV.BIN` backup was removed.
- `PU_SC_UNEXPECTED_FILE`: an unexpected or malformed staging file was left alone.
- `PU_SC_KEPT_PREV_UNVERIFIED`: `PREV.BIN` stayed because the target is not verified complete.
- `PU_SC_KEPT_PREV_IN_USE`: `PREV.BIN` stayed because this boot needs or protects it.
- `PU_SC_DELETE_FAILED`: a removal failed and later cleanup steps stopped.
- `PU_SC_SCAN_FAILED`: the staging directory could not be listed; nothing was removed.
- `PU_STATE_MISMATCH`: cross-record consistency blocked the self-check; no file was removed.

### Boot log

Path: `VORAMNIA/STAGING/BOOT.LOG`. The file is a fixed ring of **8 slots of
512 bytes each**, with a hard file size cap of **4096 bytes** (it keeps the
last 8 boots). Every self-check removal, refusal, or unexpected-file event
appends a slot with its `PU_SC_*` code before the final boot status slot. A
clean self-check adds no event slot. The final slot is written for every
`persist_update_boot` outcome that can report a status, including `PU_OK`,
`PU_RESTORED_PREV`, `PU_NO_BACKUP`, `PU_ROLLED_BACK`, all rollback refusal
codes, and `PU_STATE_MISMATCH`. Each slot is little-endian:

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
- Bytes `32..127`: ASCII mismatch detail for a `PU_STATE_MISMATCH` slot,
  the report-upgrade notice on the final boot status slot of a format=1
  truncation or unknown-format upgrade boot, or `report=BOOT.RPT write failed`
  appended on the final boot status slot when `BOOT.RPT` cannot be written;
  zero-filled when the slot has no detail.
- Bytes `128..131`: uint32 process boot step. This is `1` for the first
  process boot and increases once per boot status record. Self-check event
  records share the process boot step of the boot that wrote them.
- Bytes `132..511`: zero padding. The checksum covers bytes `32..127` too.

For a mismatch boot, the detail bytes hold the exact message
`mismatch=<record> stale (<reason>)` without a newline. A damaged format=1
report boot logs `report=format 1 truncated; kept readable history` once on
its final status slot. An unknown report format boot logs
`report=unknown format <value>; preserved as BOOT.RPT.OLD` once on its final
status slot. A boot whose `BOOT.RPT` write or rename fails appends
`report=BOOT.RPT write failed` to its final status slot detail (after any
mismatch or report notice, separated by `; `). Other slots leave these bytes
zero. If a mismatch and a report
notice occur in the same boot, the final log slot carries the mismatch first,
followed by `; ` and the notice; the report `mismatch=` line stays exact.

The next sequence number is one more than the largest trusted version 1
sequence already in the file. The preferred slot is `(sequence - 1) % 8`. If
that slot is empty or a valid version 1 slot, it is used (the oldest valid
slot is replaced on normal wrap). If it holds a future-version, wrong-magic,
or otherwise invalid complete slot, that slot is left unchanged and the write
goes to the first empty slot, or else the oldest valid version 1 slot. If no
safe slot exists, nothing is written and `BOOT.LOG` stays byte-for-byte
unchanged. A partial trailing slot is discarded and healed by the next write.
The complete 4096-byte image is written to `VORAMNIA/STAGING/BOOT.LOG.TMP`
and then renamed to `BOOT.LOG`, so a torn temp write leaves the previous log
intact. The log file is always exactly 4096 bytes and never grows past that
cap; an existing oversized file is replaced with a fresh 4096-byte image.

`persist_update_boot_log_read` scans all complete 512-byte slots, skips
future-version, wrong-magic, checksum-bad, bad-code, and partial trailing
slots, sorts valid version 1 entries by sequence number, and drops repeated
sequence numbers (keeping the first physical slot occurrence). A bad or torn
slot never hides older good slots, and reading never writes or deletes
anything. `persist_update_boot_log_dump` uses that read function only and
emits one line per kept slot, oldest to newest, in the form
`seq=<n> code=<PU_NAME> hash=<16 hex digits>`, or
`seq=<n> code=<PU_NAME> hash=<16 hex digits> detail=<mismatch message>` when
the mismatch detail is non-empty, or `BOOT.LOG: no valid slots` when none are
valid. The emit callback keeps the routine usable both in tests and in a
manual host run without adding stdio to the freestanding update code.

### Untrusted boot-log slots

A slot from a half-written flash, a wrong magic, or a newer format version is
not trusted as history. Complete slots are classified as empty, valid
version 1, future version, wrong magic, or invalid. Slot numbers in the report
are 1-based (`1` through `8`):

- **Wrong magic.** Treated as unknown, never counted as history, preserved
  unchanged, and named once with `log-slot=<n> skipped (bad magic)`.
- **Future version.** Magic `VORABLG1` with version greater than `1` is kept
  unread, never overwritten, named once with
  `log-slot=<n> unread (newer firmware wrote it)`, and the boot continues.
- **Backwards or repeated record number.** Valid version 1 slots are ordered
  by record number. A repeated record is dropped, keeping the first physical
  occurrence, and named once with `log-record=<n> repeated; dropped`.
- **All slots invalid.** When every one of the 8 complete slots is untrusted
  with no valid or empty slot, no new slot is written, `BOOT.LOG` stays
  unchanged, boot still completes, and the report has `log=unreadable` once and
  `history=0`.

The report prints `log=unreadable` first, then slot notices in slot order,
then repeat notices in record order, all after `log=wrapped` (if present) and
before any `mismatch=` line and `history=`.

### Boot report

Path: `VORAMNIA/STAGING/BOOT.RPT`. After each boot appends its final boot
status slot, boot rewrites this file as plain ASCII with one fact per line.
The exact layout is:

```text
VORAMNIA BOOT REPORT
format=2
boot=<step>
record=<log-record>
status=<code>
selfcheck=<code>
log=wrapped
mismatch=<record> stale (<reason>)
no-space=<path>
history=N
boot=<step> record=<log-record> status=<code>
...
end
```

The `log=wrapped` line is present only when this boot overwrote an existing
valid `BOOT.LOG` slot, and appears once. Untrusted log lines appear there when
applicable: `log=unreadable`, `log-slot=<n> skipped (bad magic)`,
`log-slot=<n> unread (newer firmware wrote it)`, and
`log-record=<n> repeated; dropped`, each once. The `mismatch=` line is present
only when `status=PU_STATE_MISMATCH`; the `no-space=<path>` line is present
only when `status=PU_NO_SPACE`, naming the file that ran out once; other
reports omit both optional lines and keep the fixed layout above without them. The mismatch report shows
`selfcheck=PU_STATE_MISMATCH` and carries the same exact message stored in
`BOOT.LOG`. Example mismatch report:

```text
VORAMNIA BOOT REPORT
format=2
boot=1
record=1
status=PU_STATE_MISMATCH
selfcheck=PU_STATE_MISMATCH
mismatch=APPLIED.MKR stale (target missing)
history=1
boot=1 record=1 status=PU_STATE_MISMATCH
end
```

The first line is exactly `VORAMNIA BOOT REPORT`. `format=2` is the report
format number. `boot=<step>` is the process boot step: boot 1 of the sequence
is `boot=1`, boot 2 is `boot=2`, and so on. `record=<log-record>` keeps the
same sequence number the final boot status slot used in `BOOT.LOG`. Each
history line has the form `boot=<step> record=<log-record> status=<code>`,
oldest first, taken from the valid entries in the boot log ring. Self-check
event slots share the process boot step of the boot that wrote them, so a
self-check record on boot 2 shows `boot=2 record=<log-record> status=PU_SC_*`.
`status=<code>` is the final boot status code and `selfcheck=<code>` is the
self-check code from that boot, or `PU_STATE_MISMATCH` when the consistency
check blocked the self-check. `history=N` gives the number of history lines
after it and counts only trusted version 1 entries after reordering, duplicate
drop, and any ring wrap; when the cap trims lines, it matches the lines
actually present. Up to 8 history lines are emitted; normally the current
boot's final status slot is included (and is last). If the log is unreadable,
no slot is written, `record` shows the next sequence number, and `history=0`.
`end` is the last line.

There are no binary fields. The report contains only these fixed words,
numbers, and code names; it never contains secrets or file contents. Every
report, including a `format=1` upgrade, is at most **512 bytes**. When
emitting the full history would exceed 512 bytes, the oldest history lines are
dropped first until the report fits, but the newest entry is always kept. If
that newest entry alone is too large for the remaining budget, its line is
shortened in place with a visible `...` marker and still ends with a newline;
the report stays complete ASCII ending in `end`. The report is rewritten fully
on every boot through `VORAMNIA/STAGING/BOOT.RPT.TMP` and then renamed over
`BOOT.RPT`, so a write failure leaves the old report intact. A failed report
write or read-only store does not change the boot result. On a report write
or rename failure, the report temp file is removed when possible, the old
`BOOT.RPT` stays unchanged, and the final `BOOT.LOG` status slot records
`report=BOOT.RPT write failed`; the applied target and marker stay correct.
On read-only staging, nothing is written and the returned code is
`PU_STAGING_READ_ONLY` once.

**Cap rules**

| What fills | What is dropped | What the user sees |
| --- | --- | --- |
| `BOOT.RPT` reaches 512 bytes | oldest history lines first; newest entry never dropped | smaller `history=N`, valid `end`, report at most 512 bytes |
| One history entry exceeds its remaining report budget | its line is shortened in place, then kept | visible trailing `...` marker on that line |
| `BOOT.LOG` has 8 valid slots and a boot adds one | oldest valid slot at `(sequence - 1) % 8`; newest 8 valid slots kept | one `log=wrapped` line in `BOOT.RPT`; `history=N` counts only trusted entries |
| `BOOT.LOG` has future-version, wrong-magic, or invalid slots | untrusted slot bytes never overwritten; next write uses an empty slot or oldest valid version 1 slot, else no write | one notice per bad/future slot or repeated record; `log=unreadable` once and `history=0` if all 8 slots are untrusted |
| Unknown `BOOT.RPT` format | current report becomes `BOOT.RPT.OLD`; existing `OLD` shifts to `OLD.1` (older copies up to `OLD.8`) | both files kept byte-for-byte; one `report=unknown format <value>; preserved as BOOT.RPT.OLD` log detail |

A host-process test-only override `VORAMNIA_REPORT_ENTRY_MAX` can lower the
per-entry display budget so the single-entry shortening path is tested without
a 512-byte entry. It is compiled only with `-DVORAMNIA_TEST_REPORT_LIMITS` in
the process harness, is unset and off by default, and does not affect
production builds.

Boot reads the existing `BOOT.RPT` only to choose the report path. A missing
report, or a file without the exact `VORAMNIA BOOT REPORT` header and a
complete `format=` line, is treated as garbage and replaced cleanly as before.
The format line selects one of three paths:

1. **`format=2` downgrade guard.** The existing format=2 report is not used
   for history. Boot writes the new format=2 report from the valid `BOOT.LOG`
   entries exactly as before: same layout, same 512-byte trim rule, same
   self-check behavior including removing an unneeded `PREV.BIN`, no notice,
   and no `BOOT.RPT.OLD` copy.
2. **`format=1` upgrade.** The older writer emitted `boot=<log-record>
   status=<code>` history lines with no `record` field. Boot reads those
   complete lines in order, keeps the readable ones, and writes a clean
   `format=2` report. Each kept line uses its old `boot` record number as
   `record` and a normalized process `boot` step; the current boot entry is
   appended with `record` taken from the final `BOOT.LOG` slot. A full old
   report with 8 history lines becomes 9 lines before the cap: the 8 old
   entries in order plus the current entry. The whole upgraded report is still
   capped at 512 bytes, so if those 9 lines do not fit, the oldest history
   lines are dropped first and the newest current entry is kept. The old
   report is replaced only after the new report write and rename. On this
   upgrade boot the target, `APPLIED.MKR`, `PREV.BIN`, and all existing staging
   records are left unchanged: the self-check does not remove `PREV.BIN`
   during the upgrade boot, and normal format=2 cleanup resumes on the next
   boot. The 8-slot `BOOT.LOG` ring still wraps normally and shows
   `log=wrapped` once when it overwrites a valid slot, while the old report
   keeps any history entry that the ring replaces.
   - **Torn last line or missing `history=` line.** A format=1 report with no
     final newline, a partial last line, no `end` line, a wrong history count,
     or no `history=` line does not fail the boot. Boot keeps every complete
     history line it can read before the damage (history lines are still read
     when only `history=` is absent), logs
     `report=format 1 truncated; kept readable history` once on its final
     `BOOT.LOG` slot, adds its own entry, and writes a clean `format=2`
     report. The same `PREV.BIN` preservation applies.
3. **Unknown format value.** A header with any `format=<value>` other than
   `1` or `2` is treated as unknown. Boot does not parse the body or use its
   history. Before it writes a new report it preserves the unknown report
   byte-for-byte: if `VORAMNIA/STAGING/BOOT.RPT.OLD` does not exist,
   `BOOT.RPT` is renamed to `BOOT.RPT.OLD`; if `BOOT.RPT.OLD` already exists,
   it is first moved to `BOOT.RPT.OLD.1`, older copies shift to `OLD.2` through
   `OLD.8` as needed, and the new unknown report becomes `BOOT.RPT.OLD`. No
   preserved copy is silently overwritten. If rotation or rename fails, boot
   does not write a new report and leaves the unknown file in place. After a
   successful preservation, boot logs
   `report=unknown format <value>; preserved as BOOT.RPT.OLD` once on its final
   `BOOT.LOG` slot, writes a new `format=2` report from `BOOT.LOG` only, and
   leaves the target, marker, and `PREV.BIN` unchanged on that upgrade boot.
   `BOOT.RPT.OLD` and `BOOT.RPT.OLD.1` through `.8` are known staging files:
   later boots leave them alone, and the next boot sees a `format=2` report so
   the notice is not repeated.

`tests/test_persist_update.c` adds the earlier five crash-safe cases, marker
tests (marker written only after target read-back verify, missing marker
restores `PREV`, torn marker restores `PREV`, old format record boots
normally, marker with wrong target checksum reports `PU_STATE_MISMATCH`, no
double restore on the next boot), rollback tests (good rollback, no backup, wrong checksum,
torn request, request older than the named record format, request naming the
current target, rollback then next boot `PU_OK`, and rollback after a
rolled-back boot with no backup left), and boot log tests: first boot writes
one slot, three boots keep three slots in order, ring wrap keeps the newest
and drops the oldest, torn slot skipped, partial trailing slot skipped, log
full of garbage reads cleanly and boots with `log=unreadable` and `history=0`,
log never grows past its cap, dump prints slots
oldest to newest without changing state, failed apply logs `PU_NO_BACKUP`
without touching the target, and rollback/refusal codes are logged. Staging
self-check tests cover clean staging reports clean, one `.TMP` removed,
orphaned `.PST` removed after target and marker match, `PREV.BIN` kept when
the target is unverified, unexpected and malformed files left alone with
their code, `PREV.BIN` never deleted when the same boot uses it, two boots in
a row stable with the second finding nothing, delete failure stopping later
steps, and directory scan failure reporting `PU_SC_SCAN_FAILED`. Boot report
tests cover the exact clean report, oldest-first history capped at 8, long
history dropping the oldest lines to stay under 512 bytes, a torn report
overwritten cleanly, failed report write keeping the old report and boot code,
a rollback report showing `PU_ROLLED_BACK`, and two boots in a row giving the
correct history. Cross-record consistency tests cover marker SHA wrong with no
restore, `.PST` payload hash wrong with no apply, missing target with marker
present, stale rollback request staying a rollback refusal, mismatch blocking
self-check removal, mismatch detail written to `BOOT.LOG` and `BOOT.RPT`, a
clean set passing all checks with no code change, and a legacy target with a
marker present. The process harness adds five report-upgrade cases for an old
format=1 staging set, a torn format=1 report, a format=1 report without
`history=`, an unknown report format, and the format=2 downgrade guard, four
cap-pressure cases for report cap trimming, single-entry shortening with the
test-only entry-budget override, wrapped log visibility with trusted history,
and two unknown-format rotations preserving both `BOOT.RPT.OLD` and
`BOOT.RPT.OLD.1`, plus five untrusted-slot cases for wrong magic, a future
version, backwards/repeated record numbers, future-version bytes unchanged on
a full log, and an all-invalid log booting with `history=0` and one
`log=unreadable` line, plus five unwritable-staging cases for out-of-space
target/temp/marker write stops, read-only staging, forced marker failure
restore, and report temp-write and rename failures. The host-only
cross-process harness is described below.

The Lab 43 network update screen calls boot recovery at entry and prints a
distinct line when it restores `PREV.BIN`, reports a staging state mismatch,
reports `PU_NO_SPACE` or `PU_STAGING_READ_ONLY`, completes a rollback request,
or refuses a rollback request, followed by `STAGING SELF-CHECK: <code>`.
A read-only staging boot prints `STAGING READ-ONLY - CURRENT TARGET
UNCHANGED.` and `STAGING SELF-CHECK: PU_STAGING_READ_ONLY` once.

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

### Cross-process staging sequence harness (host only)

`tests/disk_update_io.c` and `tests/disk_update_io.h` provide a directory-backed
`signed_update_io` for host tests only. It stores every file under a real temp
directory, maps the production relative paths to that directory, rejects
absolute paths and `..`, and uses real `open`, `read`, `write`, `mkdir`,
`rename`, `unlink`, `opendir`, `statvfs`, and `fsync` calls on files and
parent directories. It has no in-memory file table. Production builds do not
compile these files or the harness.

`tests/test_persist_update_process.c` builds one binary,
`build/test_persist_update_process`. Running it with no arguments runs all
four scenarios, the five torn-write cases, the five report-upgrade cases, the
four cap-pressure cases, the five untrusted-slot cases, the five
unwritable-staging cases, and the 40-seed crash fuzz below.
Each boot step is a separate exec'd child process of the same binary, so no
memory state survives between boots; the only shared state is the real files
in the scenario temp directory. The internal subcommands, each performing one
boot step on a temp root, are `boot <root>`, `boot-code <root>`, `boot-nospace-target|temp|marker <root>`,
`boot-readonly <root>`, `apply-marker-fail <root>`,
`boot-report-write-fail|boot-report-rename-fail <root>`, `boot-apply
<root>`, `boot-apply-rollback-ready <root>`, `boot-apply-crash <root>`,
`boot-apply-crash-partial <root>`, and `boot-apply-fuzz <root> <point>
<partial-bytes>`. The parent checks child exit status; the crash steps must
end by signal `SIGKILL`. The test-only `VORAMNIA_REPORT_ENTRY_MAX` environment
value is read only by this harness build (compiled with
`-DVORAMNIA_TEST_REPORT_LIMITS`); unset by default, it leaves the normal
512-byte remaining-budget rule unchanged and is used by Case 13 to exercise
shortening quickly. Each scenario uses a fresh
`/tmp/voramnia-persist-process-<tag>-XXXXXX` directory and removes it after
its assertions.

Invocation:

```sh
cd Voramnia
./build/test_persist_update_process
```

The normal full test build compiles and runs it by `make test` (the same
flagged `test` command used for the rest of the suite), after the in-memory
and fault-injection tests. The harness prints one labelled final `BOOT.RPT`
for each scenario and torn-write case. Each block has its own header line
naming the scenario, such as `=== Scenario B: 3 process boots; step
1=PU_NO_BACKUP, step 2=PU_RESTORED_PREV, step 3=PU_OK ===`, followed by
`--- final BOOT.RPT ---`. Set `VORAMNIA_SHOW_SCENARIO_LOGS=1` to also print
`--- final BOOT.LOG ---` and the final `BOOT.LOG` dump for each case. The
harness is in the host `test` target only and is not part of `all`,
`build/EFI/BOOT/BOOTX64.EFI`, or `build/voramnia.img`.

The four scenarios:

1. **A, clean apply.** Starts with an installed version `2` target and matching
   marker. Boot 1 (`boot-apply`) stages the new payload in
   `BOOTX64.EFI.PST`, applies it through the production apply path, then runs
   `persist_update_boot_report` and reaches `PU_OK` with the existing self-check
   removing the orphan `.PST` and old `PREV.BIN`. Boot 2 (`boot`) finds no work
   and reports `PU_OK` with `PU_SC_CLEAN`.
2. **B, power loss mid-apply.** Starts with a raw legacy target file and no
   marker. Boot 1 (`boot-apply-crash`) first runs boot recovery and records
   `PU_NO_BACKUP` with `PU_SC_CLEAN`, then stages the new payload and starts the
   real apply. The disk `rename_file` callback raises `SIGKILL` after the target
   temp record has been written and fsynced but before the rename. The parent
   confirms the child died by `SIGKILL` and that the valid target temp record,
   `PREV.BIN`, and `.PST` remain on disk while the raw target and absence of
   the marker are unchanged. Boot 2 (`boot`) deletes the temp record, restores
   `PREV.BIN`, writes its marker, and reports `PU_RESTORED_PREV`; the self-check
   removes the orphan `.PST` and keeps `PREV.BIN` in use. Boot 3 (`boot`)
   reports `PU_OK` and removes `PREV.BIN`.
3. **C, rollback.** Starts with an installed version `2` target and matching
   marker. Boot 1 (`boot-apply-rollback-ready`) reports the old installed target
   as `PU_OK` with `PU_SC_CLEAN`, then stages and applies the new payload after
   that report so `PREV.BIN`, the new marker, and `.PST` remain for the next
   boot. The parent writes a real `ROLLBACK.REQ` naming the verified
   `PREV.BIN` payload hash (the rollback target). Boot 2 (`boot`) reports
   `PU_ROLLED_BACK`, removes the orphan `.PST`, and keeps `PREV.BIN`. Boot 3
   (`boot`) reports `PU_OK` and removes `PREV.BIN`.
4. **D, mismatch.** Starts with an installed version `2` target and matching
   marker. Boot 1 (`boot-apply`) stages, applies, and reaches `PU_OK`, removing
   the orphan `.PST` and old `PREV.BIN`. The parent reads the real target file,
   flips one payload byte, and writes the file back with fsync. Boot 2 (`boot`)
   reports `PU_STATE_MISMATCH` with `selfcheck=PU_STATE_MISMATCH` and
   `mismatch=APPLIED.MKR stale (target invalid)`, changes no staging record,
   and skips the self-check. Boot 3 (`boot`) reports the same mismatch again.
   The harness snapshots the target bytes, marker bytes, and non-log staging
   names before boot 2 and proves they are unchanged after boot 2 and boot 3;
   `BOOT.LOG` and `BOOT.RPT` are rewritten as required for reporting.

After every boot step the harness asserts the exact bytes of `BOOT.RPT` and
the exact `persist_update_boot_log_dump` output for `BOOT.LOG`, including
sequence numbers oldest to newest, status codes, payload hash prefixes, and
mismatch detail. `BOOT.LOG` keeps its existing self-check event slots; in
addition, each completed boot adds exactly one final boot-status record, and
the harness asserts one such record per boot in order: Scenario A `PU_OK`,
`PU_OK`; Scenario B `PU_NO_BACKUP`, `PU_RESTORED_PREV`, `PU_OK`; Scenario C
`PU_OK`, `PU_ROLLED_BACK`, `PU_OK`; Scenario D `PU_OK`, `PU_STATE_MISMATCH`,
`PU_STATE_MISMATCH`.

Reports do not accumulate across scenarios: each scenario starts in its own
temp directory with no log or report. `BOOT.RPT` now reads in process steps:
`boot=<step>` is the process boot step and `record=<log-record>` keeps the
`BOOT.LOG` sequence number. A self-check can write one or more `PU_SC_*`
event records before the final status record for the same process boot; those
records carry the same process boot step. For example, Scenario B has three
process boots and six log records. Process boot 1 writes record 1
`PU_NO_BACKUP` (`boot=1 record=1`). Process boot 2 writes self-check records
2 `PU_SC_REMOVED_ORPHAN_PST`, 3 `PU_SC_KEPT_PREV_IN_USE`, and final record 4
`PU_RESTORED_PREV`, all with `boot=2`. Process boot 3 writes self-check record
5 `PU_SC_REMOVED_PREV` and final record 6 `PU_OK`, both with `boot=3`. Its
final report headline is `boot=3` and `record=6`.

The five torn-write cases use the same child-process harness and assert the
exact `BOOT.RPT` bytes and `BOOT.LOG` dump after the test boot:

2. **Torn `BOOT.LOG` tail.** After two clean setup boots, the parent truncates
   `BOOT.LOG` to two complete slots plus 200 bytes of a third slot. The boot
   ignores the incomplete tail even though its first bytes start with the
   right magic, keeps records 1 and 2, writes its own record 3 over the bad
   slot, and reports `PU_OK` with `PU_SC_CLEAN` and history 1, 2, 3. The final
   log is again 4096 bytes and slot 3 holds sequence 3.
3. **Full `BOOT.LOG` wrap.** Eight clean child boots fill all eight slots.
   A ninth boot writes sequence 9 into slot 1, replacing the oldest sequence
   1. The log dump and report both list records 2 through 9 oldest-first with
   process steps 2 through 9, and the report has `boot=9`, `record=9`,
   `status=PU_OK`, `selfcheck=PU_SC_CLEAN`, one `log=wrapped` line, and
   `history=8` with those eight lines.
4. **Torn `BOOT.RPT` temp.** The parent leaves a partial `BOOT.RPT.TMP` with
   fake content and no final `BOOT.RPT`, then boots. The leftover temp is
   removed by the self-check and logged as `PU_SC_REMOVED_TMP`; the boot writes
   a complete report with `boot=1`, `record=2`, `status=PU_OK`,
   `selfcheck=PU_SC_REMOVED_TMP`, and history lines `boot=1 record=1
   status=PU_SC_REMOVED_TMP` and `boot=1 record=2 status=PU_OK`. The final temp
   file is absent, and the fake temp content never appears in the report.
5. **Bad middle `BOOT.LOG` slot.** Four clean child boots fill records 1 to 4;
   the parent corrupts the magic of the middle slot holding sequence 2. The
   next boot skips that slot, names it once as `log-slot=2 skipped (bad magic)`,
   keeps valid records in order, writes sequence 5 as process boot step 5, and
   reports `boot=5`, `record=5`, `status=PU_OK`, `selfcheck=PU_SC_CLEAN`, and
   history `boot=1 record=1`, `boot=3 record=3`, `boot=4 record=4`,
   `boot=5 record=5`.
6. **SIGKILL during a temp write.** Process boot 1 starts from the same raw
   legacy target as Scenario B, writes the new `.PST`, saves and verifies
   `PREV.BIN`, then the host disk `write_file` callback writes only 64 bytes of
   the target temp record and raises `SIGKILL` before fsync or close. The parent
   checks the exact 64-byte partial record and that the target temp record does
   not verify. Process boot 2 restores `PREV.BIN` with `PU_RESTORED_PREV` and
   process boot 3 reaches `PU_OK`, with the same exact reports and log records
   as Scenario B. The partial-write kill hook is test-only in
   `tests/disk_update_io.c`.

The five report-upgrade cases also use the child-process harness. Each starts
from hand-written staging files and asserts the exact before/after report,
log, and preserved records:

7. **Old format=1 staging upgrade.** Hand-write a version 2 target record,
   `APPLIED.MKR` for that target, a matching `PREV.BIN`, an old 8-slot
   `BOOT.LOG` with zero boot-step fields, and a format=1 `BOOT.RPT` with 8
   history entries (`boot=1` to `boot=8`, no `record=`). Boot reports
   `boot=9`, `record=9`, `status=PU_OK`, `selfcheck=PU_SC_CLEAN`, `log=wrapped`,
   `history=9`
   with the 8 old lines converted in order to `boot=1 record=1` through
   `boot=8 record=8` and the new `boot=9 record=9` line. The target, marker,
   and `PREV.BIN` stay byte-for-byte unchanged, old log slots 2 through 8 stay
   unchanged, no `BOOT.RPT.OLD` exists, and no notice is logged.
8. **Torn format=1 last line.** The old report declares `history=4` but its
   last line is torn at `boot=4 status=PU_O` with no newline. Boot
   keeps the 3 complete old lines, logs
   `report=format 1 truncated; kept readable history` once on the final log
   slot, and writes `boot=5`, `record=5`, `status=PU_OK`, `history=4` with old
   records 1 to 3 plus its own record 5. Target, marker, and `PREV.BIN` stay
   unchanged.
9. **Format=1 report without `history=`.** The old report has complete
   `boot=<n> status=<code>` history lines and `end` but no `history=` line.
   Boot keeps all 3 readable lines, logs the truncation notice once, and
   writes `boot=4`, `record=4`, `status=PU_OK`, `history=4` with records 1 to
   4. Target, marker, and `PREV.BIN` stay unchanged.
10. **Unknown report format.** Hand-write a `format=7` report. Boot copies it
    byte-for-byte to `BOOT.RPT.OLD`, logs
    `report=unknown format 7; preserved as BOOT.RPT.OLD` once, and writes a
    clean `format=2` report with `boot=1`, `record=1`, `status=PU_OK`,
    `history=1` using only the new log entry. Target, marker, and `PREV.BIN`
    stay unchanged. A second boot sees the format=2 report, leaves
    `BOOT.RPT.OLD` alone without another notice, removes `PREV.BIN` as normal
    format=2 cleanup, and reports `boot=2`, `record=3`,
    `selfcheck=PU_SC_REMOVED_PREV`, `history=3`.
11. **Format=2 downgrade guard.** Hand-write a stale `format=2` report and an
    unneeded `PREV.BIN`. Boot ignores the stale report content, logs
    `PU_SC_REMOVED_PREV`, removes `PREV.BIN`, and writes the same exact
    `format=2` report as before: `boot=1`, `record=2`, `status=PU_OK`,
    `selfcheck=PU_SC_REMOVED_PREV`, `history=2`. No notice and no
    `BOOT.RPT.OLD` are produced.

The four cap-pressure cases also use the child-process harness and assert exact
report bytes and log dump:

12. **Report cap with 8 long history entries.** Hand-write a format=1 report
    with 8 long `PU_ROLLBACK_BACKUP_MISMATCH` history lines (422 bytes, at most
    512) and a matching old 8-slot log. Boot appends its own entry (9 lines
    would be 544 bytes, over cap), drops the oldest line first, and keeps the
    newest: exact format=2 report is 493 bytes with `boot=9`, `record=9`,
    `status=PU_OK`, `selfcheck=PU_SC_CLEAN`, one `log=wrapped` line, and
    `history=8` listing records 2 through 8 plus new record 9. The log holds
    those records 2 through 9, no temp or `BOOT.RPT.OLD` exists, and target and
    marker bytes are unchanged.
13. **Single over-budget history entry.** Hand-write a valid format=2 report
    with one full `PU_STATE_MISMATCH` history line and stage a wrong marker so
    the boot has one mismatch history entry. Run the child with the test-only
    `VORAMNIA_REPORT_ENTRY_MAX=32` override: the line is shortened to exact
    `boot=1 record=1 status=PU_ST...` with a visible `...` marker, the report is
    complete and at most 512 bytes, and the log holds the exact mismatch detail
    `mismatch=APPLIED.MKR stale (target hash differs)`. After restoring the
    matching marker, the next child boot parses the shortened report and
    writes a clean `boot=2`, `record=2`, `status=PU_OK`, `history=2` report with
    both records 1 and 2. Production builds keep the default remaining-budget
    limit.
14. **Wrapped log visible once.** Nine clean child boots fill and wrap the
    8-slot log. The ninth boot replaces the oldest slot with sequence 9, uses
    the newest slot, reports `boot=9`, `record=9`, `status=PU_OK`,
    `selfcheck=PU_SC_CLEAN`, exactly one `log=wrapped` line, and `history=8`
    with only trusted records 2 through 9; the exact log dump matches and the
    raw slot for sequence 9 is newest.
15. **Two unknown-format boots preserve both copies.** First hand-write a
    `format=7` report; boot preserves it byte-for-byte as `BOOT.RPT.OLD` and
    logs `report=unknown format 7; preserved as BOOT.RPT.OLD`. Then hand-write
    a `format=8` report; boot rotates the first copy to `BOOT.RPT.OLD.1`, keeps
    the second as `BOOT.RPT.OLD`, and logs
    `report=unknown format 8; preserved as BOOT.RPT.OLD`. Both files are
    asserted byte-for-byte, and a third normal format=2 boot leaves both alone
    with `PU_SC_CLEAN` and reports `history=3`. Target and marker stay
    unchanged.

The five untrusted-slot cases also use the child-process harness and assert
the exact report and log dump after the boot:

16. **Wrong magic.** Hand-write three valid slots and one slot at position 4
    with corrupted magic. Boot reports `log-slot=4 skipped (bad magic)` once,
    writes record 4 into an empty safe slot, keeps `history=4` with records 1
    to 4, leaves the bad slot bytes unchanged, and excludes it from history.
17. **Future version.** Hand-write three valid slots and a version 2 slot at
    position 4. Boot reads no record from it, reports
    `log-slot=4 unread (newer firmware wrote it)` once, continues with
    `status=PU_OK`, writes record 4 into a safe empty slot, reports `history=4`
    with records 1 to 4, and leaves all 512 future-slot bytes unchanged.
18. **Backwards and repeated record numbers.** Hand-write physical slots with
    record numbers `3, 1, 2, 2`. Boot orders them `1, 2, 3`, drops the repeat,
    reports `log-record=2 repeated; dropped` once, writes record 4, and reports
    `history=4` as records 1 to 4 (with `log=wrapped` because the repeat slot
    was reused).
19. **Future-version slot not overwritten.** Hand-write seven valid slots and
    a version 2 slot at position 8, so normal ring selection would target that
    future slot. Boot leaves all 512 future-slot bytes byte-for-byte unchanged,
    overwrites the oldest valid slot with record 8 instead, reports
    `log-slot=8 unread (newer firmware wrote it)` and `log=wrapped`, and keeps
    `history=7` for records 2 to 8.
20. **All slots invalid.** Hand-write all 8 slots with valid magic but bad
    checksums. Boot still completes `PU_OK` with `PU_SC_CLEAN`, writes no new
    slot, leaves all 4096 log bytes unchanged, reports `log=unreadable` once
    and `history=0`, and the exact log dump is `BOOT.LOG: no valid slots`.

The five unwritable-staging cases also use the child-process harness and
assert the exact report, code, log, and byte-identical files:

21. **Out of space before replace.** Start with an unmarked version 2 target
    record and a valid `PREV.BIN`, then run three child boots that force a
    full-store stop on the target rename, the target temp record, and the
    marker reservation respectively. Each child returns `PU_NO_SPACE`; the
    exact report has `status=PU_NO_SPACE`, `selfcheck=PU_SC_KEPT_PREV_UNVERIFIED`,
    one `no-space=<path>` line naming `VORAMNIA/INCOMING/BOOTX64.EFI`,
    `VORAMNIA/INCOMING/BOOTX64.EFI.TMP`, or
    `VORAMNIA/STAGING/APPLIED.MKR`, and the normal two-entry history. The
    target bytes and `PREV.BIN` bytes are read before and proved byte-identical
    after; no marker or temp remains.
22. **Read-only staging.** A clean baseline boot writes the exact `PU_OK`
    report. The next child runs with the staging store read-only: it returns
    `PU_STAGING_READ_ONLY` once (self-check out code same), verifies the
    current target, changes no file, and the exact old `BOOT.RPT`, `BOOT.LOG`,
    target, marker, and staging names stay byte-for-byte unchanged. Because a
    read-only folder cannot rewrite `BOOT.RPT`, the exact report stays the
    baseline report; the code is returned once and the UI prints it once.
23. **Marker failure after a good target.** A clean first boot writes the
    exact `PU_OK` report. The next child stages a new record and applies it
    with a forced marker write failure; the apply returns `PU_SHORT_WRITE`,
    the new target record is in place, `PREV.BIN` is intact, and no marker
    exists. The next boot detects the unmarked target, restores `PREV.BIN`,
    and writes the exact report with `status=PU_RESTORED_PREV`,
    `selfcheck=PU_SC_KEPT_PREV_IN_USE`, and four history entries including
    `PU_SC_REMOVED_ORPHAN_PST` and `PU_SC_KEPT_PREV_IN_USE`; target, marker,
    and `PREV.BIN` are byte-identical old records and the staging `.PST` is
    gone.
24. **Report temp write failure.** Start with a valid applied version 2
    target and matching marker plus an old format=2 `BOOT.RPT`. A child boot
    forces the report temp write to fail. Boot still returns `PU_OK`; the old
    report stays byte-identical, `BOOT.RPT.TMP` is absent, the target and
    marker bytes stay identical and verify, and the exact `BOOT.LOG` dump is
    `seq=1 code=PU_OK hash=<new> detail=report=BOOT.RPT write failed`.
25. **Report rename failure.** Same applied setup, but the child forces the
    final `BOOT.RPT.TMP` to `BOOT.RPT` rename to fail. Boot still returns
    `PU_OK`, removes the report temp, leaves the old report byte-identical,
    keeps the applied target and marker correct, and the exact `BOOT.LOG`
    dump records `detail=report=BOOT.RPT write failed` on its status slot.

### 40-seed crash fuzz (host only)

The process harness also runs 40 crash cases from a fixed seed list. Each
seed is expanded with the same deterministic xorshift32 routine to choose one
of six kill points and, for the partial point, a partial write size from `1`
to `303` bytes. The fixed list and mapping are in
`tests/test_persist_update_process.c`, so every run repeats exactly. It prints
one table line per seed:

```text
seed=<n> kill=<point> partial=<bytes|-> boot2=<code> boot3=<code> proof=<what-this-seed-proved>
```

Each run starts with the raw legacy target used by Scenario B. Child process
boot 1 first reports `PU_NO_BACKUP`, stages `BOOTX64.EFI.PST`, saves
`PREV.BIN`, and starts the apply. The test-only disk callbacks raise `SIGKILL`
at one of the six points, placed where the name says:

- `before-temp-file`: before the target `.TMP` file is created, after `PREV.BIN`
  is saved.
- `partway-temp-write`: after a partial target `.TMP` write, before fsync.
- `after-write-before-fsync`: after the full target `.TMP` write, before fsync.
- `after-fsync-before-rename`: after the target `.TMP` write is fsynced, before
  the rename over the target starts.
- `after-rename`: after the target rename and its parent-directory fsyncs,
  before target read-back verify and marker write.
- `after-report-written`: after apply returns `PU_APPLIED` (target renamed and
  flushed, then `APPLIED.MKR` written, flushed, and verified), boot 1 runs
  `persist_update_boot_report` again and the kill lands after the report rename
  and fsync. This is after the report that says the update was applied, not
  after the first `PU_NO_BACKUP` report. All 40 seeds reach the apply step; the
  `proof=` column records what each seed proved.

The parent then starts child process boot 2 and boot 3 and checks these
invariants after the kill, after boot 2, and after boot 3:

- The staging directory is one of the allowed states: only log and report;
  log, report, `.PST`, and `PREV.BIN`; log, report, marker, and `PREV.BIN` after
  restore; or log, report, and marker after the final boot.
- A partial target temp file is an exact record prefix and never verifies as a
  real record. A complete temp file verifies as the new record. Recovery boot
  2 deletes any leftover temp and keeps the target valid.
- `BOOT.RPT` is either the old complete report or the new complete report. At
  every phase it must match the full `format=2` report built from the valid
  `BOOT.LOG` records, and `BOOT.RPT.TMP` must be absent.
- `BOOT.LOG` is 4096 bytes and holds only complete records in sequence order,
  with valid magic, version, checksum, process boot step, and zero padding.
- If `BOOT.RPT` or `BOOT.LOG` says an update was applied (`PU_OK` with the new
  target hash), the target record and `APPLIED.MKR` must both be present and
  match that full hash. The harness fails and names the seed if either record
  is absent, invalid, or has a different hash.
- The five apply kill points recover with boot 2 `PU_RESTORED_PREV` and boot 3
  `PU_OK`. `after-report-written` leaves boot 2 and boot 3 at `PU_OK` with
  `PU_SC_CLEAN`, proving the complete applied target and marker were durable
  before the report existed.

The normal harness stops at the first broken invariant and names the seed, for
example:

```text
FAIL: crash fuzz seed=101 kill=partway-temp-write broke an invariant; re-run alone with VORAMNIA_FUZZ_SEED=101 ./build/test_persist_update_process
```

Re-run one case from the fixed list alone:

```sh
cd Voramnia
VORAMNIA_FUZZ_SEED=101 ./build/test_persist_update_process
```

The seed must be one of the 40 fixed seeds. Any other value exits with status
2. When the switch is set, the harness runs only that one fuzz case and prints
its table line and a PASS line.

Still unverified on real hardware: physical PCIe link and DMA completion,
real firmware ALIVE and shutdown, hardware RX_POINTERS timing, RF-kill
straps, interrupt delivery, actual join/TX/RX with an access point, real UEFI
USB writes, apply, and boot.
