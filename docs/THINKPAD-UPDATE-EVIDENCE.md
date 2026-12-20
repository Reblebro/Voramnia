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

Read-only staging cannot write `BOOT.RPT` or `BOOT.LOG`. The report file keeps its old bytes. The code is returned once and the Lab 43 screen prints `STAGING READ-ONLY - CURRENT TARGET UNCHANGED.` and `STAGING SELF-CHECK: PU_STAGING_READ_ONLY` once. This is the documented limit, not a failed report write.

## 2. What is only modelled

These failures are simulated by the host harness. They have never happened on real hardware:

- Power loss: the child-process harness sends `SIGKILL` at chosen points. Real power removal is untested.
- A full ESP: the test callback reports fewer free bytes or a full-store write error. No real full FAT volume was tested.
- A read-only ESP: the test callback reports a read-only store. No real write-protected ESP was tested.
- A real flash write error: the harness injects short writes, bad read-back, and rename failures. No real USB flash controller error was tested.
- A real newer-firmware slot: the harness writes a log slot with a higher format version by hand. No newer firmware wrote one.

The process harness uses real files in a temporary directory and separate child processes on the host. It does not boot UEFI, does not write a USB drive, and does not touch the ESP. Real UEFI USB writes, apply, and boot remain unverified.

## 3. The one command to run on the ThinkPad

Run this from the repository root on the ThinkPad in Pop!_OS. It builds and runs only the host process harness. It does not boot the ThinkPad firmware and does not write the USB or ESP.

```sh
mkdir -p build && cc -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -DVORAMNIA_TEST_REPORT_LIMITS -Isrc tests/test_persist_update_process.c tests/disk_update_io.c src/persist_update.c src/update_manifest.c -o build/test_persist_update_process && ./build/test_persist_update_process
```

For a pass, exit status is 0, no `FAIL:` line appears, and there are 30 lines starting with `PASS:`. The screen output starts with:

```text
=== Scenario A: 2 process boots; step 1=PU_OK, step 2=PU_OK ===
--- final BOOT.RPT ---
```

The screen output ends with:

```text
PASS: crash fuzz killed 40 fixed seeds across all six points and held every invariant
PASS: persistent process harness proves four staging scenarios, five torn-write cases, five report-upgrade cases, four cap-pressure cases, five untrusted-slot cases, five unwritable-staging cases, and the 40-seed crash fuzz using real directory-backed files and separate child processes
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

## 5. Open design questions for the owner

Answer by number.

1. **Radio-blocked regular firmware.** The integrated INIT path maps a verified radio-blocked ALIVE to `IWL_INIT_RADIO_BLOCKED` / `IWL_BOOT_RX_RADIO_BLOCKED` ("FIRMWARE REPLY - RADIO BLOCKED"). The runtime path still maps it to `IWL_RT_ALIVE` / `IWL_BOOT_RT_NO_ALIVE` ("8265 REGULAR FIRMWARE NO REPLY"). Should the runtime path get its own result and text, or stay generic?
2. **DHCP NAK and DNS NXDOMAIN/bad replies.** Both map to `IWL_JOIN_ERR_BAD_FRAME` and "WPA2 JOIN REJECTED" at `JOIN DHCP WAIT` / `JOIN DNS WAIT`. Should they get distinct error codes and texts instead of the existing `BAD_FRAME` path?
3. **Fixed retry policy.** Join auth/assoc/EAPOL, DHCP, DNS, ICMP, update DNS, and update TCP use a fixed 4 retries (5 sends). Update TCP RST uses 4 restarts (5 SYNs). Is that fixed retry policy intended for every path?
