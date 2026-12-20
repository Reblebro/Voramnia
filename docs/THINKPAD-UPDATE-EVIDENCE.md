# ThinkPad persistent update evidence

This note covers the persistent signed update path only. It lists what the host tests prove, what they only model, and the decisions still needed before real hardware. It contains no hardware test result.

## 1. What is guaranteed

| Guarantee | Code file | Harness case that proves it |
| --- | --- | --- |
| Clean apply: a staged package is checked, backed up, and renamed into place. Boot reports `PU_OK` and removes leftover staging files. | `src/persist_update.c` | `tests/test_persist_update_process.c` Scenario A; `tests/test_persist_update.c` good write, read-back compare, and apply |
| Backup: before the target changes, the current valid target is saved to `PREV.BIN` and verified. A bad backup stops the update and leaves the old target working. | `src/persist_update.c` | `tests/test_persist_update_faults.c` backup short write and backup bad checksum; `tests/test_persist_update_process.c` Scenario B |
| Restore on power loss at each kill point: after a cut, boot leaves the old target unchanged, or restores `PREV.BIN` with `PU_RESTORED_PREV`, or reports `PU_NO_BACKUP` without touching a corrupt target. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 6 and 40-seed crash fuzz across all six kill points; `tests/test_persist_update_faults.c` all 11 power-cut cases |
| Rollback request: a valid `ROLLBACK.REQ` restores the verified `PREV.BIN`, removes the request, and reports `PU_ROLLED_BACK`. The next clean boot reports `PU_OK`. | `src/persist_update.c` | `tests/test_persist_update_process.c` Scenario C; `tests/test_persist_update.c` good rollback and refusal cases |
| Format upgrade: a format=1 report upgrades to format=2 and keeps readable history. Unknown formats are preserved, not parsed. A format=2 report is rebuilt from the log. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 7, Case 8, Case 9, Case 10, and Case 11 |
| Report and log caps: `BOOT.RPT` stays at or below 512 bytes and `BOOT.LOG` stays at or below 4096 bytes (8 slots). Old history is dropped first and a wrap is shown once. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 3, Case 12, Case 13, and Case 14 |
| Untrusted slots: bad, repeated, or newer-version log slots are not trusted or overwritten. Boot continues and names each one once. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 2, Case 5, Case 16, Case 17, Case 18, Case 19, and Case 20 |
| No space: a full store stops before the target is replaced. The report names the full file once in `no-space=<path>`. The target and `PREV.BIN` stay byte-identical. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 21a, Case 21b, and Case 21c |
| Read-only staging: when staging cannot be written, nothing changes and the current target stays bootable. Boot returns `PU_STAGING_READ_ONLY` once. | `src/persist_update.c`, `src/uefi_signed_update.c` | `tests/test_persist_update_process.c` Case 22 |
| Marker failure: when the target was renamed but the marker write fails, the next boot detects the unmarked target, restores `PREV.BIN`, and reports `PU_RESTORED_PREV`. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 23 |
| Report write failure: when `BOOT.RPT` cannot be written or renamed, boot still succeeds. The old report and the applied target and marker stay intact. `BOOT.LOG` records `report=BOOT.RPT write failed`. | `src/persist_update.c` | `tests/test_persist_update_process.c` Case 24 and Case 25 |
| Dry run: the harness command with `--dry-run` reads the target, staged record, backup path, consistency and space, prints every step in order, and stops with a named blocker. It performs no write, rename, delete, or log update, so every file including `BOOT.LOG` and `BOOT.RPT` stays byte-identical. | `src/persist_update.c` | `tests/test_persist_update_process.c` dry-run good set, five blocker cases, and two-run unchanged case |

Read-only staging cannot write `BOOT.RPT` or `BOOT.LOG`. The report file keeps its old bytes. The code is returned once and the Lab 43 screen prints `STAGING READ-ONLY - CURRENT TARGET UNCHANGED.` and `STAGING SELF-CHECK: PU_STAGING_READ_ONLY` once. This is the documented limit, not a failed report write.

## 2. What is only modelled

These failures are simulated by the host harness. They have never happened on real hardware:

- Power loss: the child-process harness sends `SIGKILL` at chosen points. Real power removal is untested.
- A full ESP: the test callback reports fewer free bytes or a full-store write error. No real full FAT volume was tested.
- A read-only ESP: the test callback reports a read-only store. No real write-protected ESP was tested.
- A real flash write error: the harness injects short writes, bad read-back, and rename failures. No real USB flash controller error was tested.
- A real newer-firmware slot: the harness writes a log slot with a higher format version by hand. No newer firmware wrote one.
- Dry-run blockers: host permission checks and injected failure callbacks model read-only staging, an unwritable `PREV.BIN`, and a full store. The dry-run itself was run only against temporary host directories. A real mounted USB dry run is untested.

The process harness uses real files in a temporary directory and separate child processes on the host. It does not boot UEFI, does not write a USB drive, and does not touch the ESP. Real UEFI USB writes, apply, and boot remain unverified.

## 3. The one command to run on the ThinkPad

Run this from the repository root on the ThinkPad in Pop!_OS. It builds and runs only the host process harness. It does not boot the ThinkPad firmware and does not write the USB or ESP.

```sh
mkdir -p build && cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_TEST_REPORT_LIMITS -Isrc tests/test_persist_update_process.c tests/disk_update_io.c src/persist_update.c src/update_manifest.c -o build/test_persist_update_process && ./build/test_persist_update_process
```

To inspect a staging set on a mounted USB without changing it, run the same binary with the flag and the USB mount root (the directory that contains `VORAMNIA`):

```sh
./build/test_persist_update_process --dry-run /path/to/usb-root
```

It exits 0 for `result: READY` and 1 for `result: BLOCKED`. It prints the numbered steps and names a blocker with a `blocker=` line for missing package, bad package hash, backup not writable, not enough space, or staging read-only. It never writes, renames, deletes, or updates `BOOT.LOG` or `BOOT.RPT`.

For a pass, exit status is 0, no `FAIL:` line appears, and there are 37 lines starting with `PASS:`. The screen output starts with:

```text
=== Scenario A: 2 process boots; step 1=PU_OK, step 2=PU_OK ===
--- final BOOT.RPT ---
```

The screen output ends with:

```text
PASS: crash fuzz killed 40 fixed seeds across all six points and held every invariant
PASS: persistent process harness proves four staging scenarios, five torn-write cases, five report-upgrade cases, four cap-pressure cases, five untrusted-slot cases, five unwritable-staging cases, seven dry-run child-process cases, and the 40-seed crash fuzz using real directory-backed files and separate child processes
```

The Scenario A report for a clean pass must be exactly:

```text
VORAMNIA BOOT REPORT
format=2
boot=2
record=4
status=PU_OK
selfcheck=PU_SC_CLEAN
history=4
boot=1 record=1 status=PU_SC_REMOVED_ORPHAN_PST
boot=1 record=2 status=PU_SC_REMOVED_PREV
boot=1 record=3 status=PU_OK
boot=2 record=4 status=PU_OK
end
```

## 4. The five things to look at if it fails

1. **The failing case line on the screen.** The harness stops at the first broken check and names the case. That means the named invariant failed. Read `tests/test_persist_update_process.c` at that case, and `tests/disk_update_io.c` if a disk hook is involved.
2. **A crash fuzz failure.** The output names `seed=...`, the kill point, and says to re-run with `VORAMNIA_FUZZ_SEED=<seed> ./build/test_persist_update_process`. That means recovery after a cut at that point broke an invariant. Read `tests/test_persist_update_process.c` for the fuzz plan and `tests/disk_update_io.c` for the kill hook.
3. **The `status=` line in the report.** Read the final report printed by the case or `VORAMNIA/STAGING/BOOT.RPT`. `PU_OK` is clean. `PU_RESTORED_PREV` means the old backup was restored. `PU_ROLLED_BACK` means the rollback request ran. `PU_STATE_MISMATCH` means staging records disagree and nothing changed. `PU_NO_SPACE` means the store is full. `PU_STAGING_READ_ONLY` means staging is not writable and the old report stays unchanged by design.
4. **The `selfcheck=`, `mismatch=`, and `no-space=` lines in the report.** Read `VORAMNIA/STAGING/BOOT.RPT`. `mismatch=<record> stale (<reason>)` names the stale record. `no-space=<path>` names the file that ran out. `selfcheck=` gives the cleanup result; `PU_SC_CLEAN` means nothing was left to remove. For read-only staging, the file keeps its old bytes, so use the screen line and the returned code.
5. **The final `BOOT.LOG` slot detail.** Read `VORAMNIA/STAGING/BOOT.LOG`, or run the harness with `VORAMNIA_SHOW_SCENARIO_LOGS=1` to print its dump. `detail=report=BOOT.RPT write failed` means boot and the applied state are good but the report did not write. A mismatch detail or report-upgrade notice explains the other report change. If `BOOT.LOG` is untrusted, the report names the bad slot and keeps older good records.

## 5. If it does not boot

Mount the USB on another machine and read these files first. Do not edit anything except the one removal below.

- `VORAMNIA/STAGING/BOOT.RPT` is the plain ASCII summary of the last boot that reached `persist_update_boot_report`: `boot=`, `record=`, `status=`, `selfcheck=`, `mismatch=`, `no-space=`, and `history=`. A report write failure leaves the old report unchanged; `BOOT.LOG` can record `report=BOOT.RPT write failed`.
- `VORAMNIA/STAGING/BOOT.LOG` is the durable step record. Each complete 512-byte slot has a sequence number, boot step, status code, and hash prefix; the newest valid slot is the last step reached. A read-only staging folder cannot update either file, so their old bytes can be stale.
- `VORAMNIA/STAGING/PREV.BIN` is the old-target backup. It exists and verifies only if apply reached the backup step and a later clean boot self-check did not remove it.
- `VORAMNIA/STAGING/APPLIED.MKR` is the completion marker for the target payload. If it matches `VORAMNIA/INCOMING/BOOTX64.EFI`, apply reached the marker step and boot returns `PU_OK`.
- A version 2 target `VORAMNIA/INCOMING/BOOTX64.EFI` without a matching `APPLIED.MKR`, or with a corrupt target, is an unfinished or bad target. `VORAMNIA/INCOMING/BOOTX64.EFI.TMP` is a leftover temp record; boot self-check removes it only when staging is writable.

**Force the old target.** From the other machine, remove exactly `VORAMNIA/STAGING/APPLIED.MKR` and leave `PREV.BIN` in place. At the next boot, `persist_update_boot_report` sees a version 2 target with no matching marker. If `PREV.BIN` verifies, it restores that payload through a verified temp record and rename, writes a new marker, and reports `PU_RESTORED_PREV`; the following boot reports `PU_OK` and removes `PREV.BIN`. This works only when `PREV.BIN` exists and verifies and no cross-record mismatch blocks the check.

**No recovery path in this code:**

- `PREV.BIN` missing, invalid, or already removed by a clean self-check: removing `APPLIED.MKR` returns `PU_NO_BACKUP` and leaves the current target unchanged. The old target bytes are gone; there is no restore path from the staging files.
- `BOOT.RPT` shows `PU_STATE_MISMATCH` (for example `mismatch=BOOTX64.EFI.PST stale (payload hash differs)`): boot skips restore and self-check because the records disagree. The code has no automatic repair path; remove or repair the named stale record before retrying.
- Staging storage is read-only: boot cannot restore `PREV.BIN` or update `BOOT.LOG`/`BOOT.RPT`. This code has no write path while the store is read-only.
- Active boot file `EFI/BOOT/BOOTX64.EFI` is damaged or the ThinkPad does not reach the Voramnia menu: the persistent staging records cover `VORAMNIA/INCOMING/BOOTX64.EFI` and are not an active-EFI backup. `signed_update_apply` replaces the active EFI file without a backup and has no automatic boot-failure rollback. From a still-runnable image, press **R** then **Y** to restore Trial 10; from Pop!_OS, run `tools/thinkpad_restore10.py` (or `tools/thinkpad_usb.py rollback`) against the USB. If no Voramnia image runs, use the untouched managed Trial 10 recovery USB.

## 6. Open design questions for the owner

Answer by number.

1. **Radio-blocked regular firmware.** The integrated INIT path maps a verified radio-blocked ALIVE to `IWL_INIT_RADIO_BLOCKED` / `IWL_BOOT_RX_RADIO_BLOCKED` ("FIRMWARE REPLY - RADIO BLOCKED"). The runtime path still maps it to `IWL_RT_ALIVE` / `IWL_BOOT_RT_NO_ALIVE` ("8265 REGULAR FIRMWARE NO REPLY"). Should the runtime path get its own result and text, or stay generic?
2. **DHCP NAK and DNS NXDOMAIN/bad replies.** Both map to `IWL_JOIN_ERR_BAD_FRAME` and "WPA2 JOIN REJECTED" at `JOIN DHCP WAIT` / `JOIN DNS WAIT`. Should they get distinct error codes and texts instead of the existing `BAD_FRAME` path?
3. **Fixed retry policy.** Join auth/assoc/EAPOL, DHCP, DNS, ICMP, update DNS, and update TCP use a fixed 4 retries (5 sends). Update TCP RST uses 4 restarts (5 SYNs). Is that fixed retry policy intended for every path?
