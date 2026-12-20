#!/usr/bin/env python3
"""Six persistent-update cases against real FAT images made by mkfs.vfat.

Every file operation in the driver goes through GNU mtools on a real FAT12
volume image. No mount is needed. This script records each tool, command,
output, image hash check, and fsck.fat result.
"""
import argparse
import hashlib
import os
import pathlib
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TRANSCRIPT = []


def say(line=""):
    print(line, flush=True)
    TRANSCRIPT.append(line)


def require_tool(name):
    path = shutil.which(name)
    if not path:
        sys.exit(f"missing required tool {name}; install dosfstools and mtools or set PATH")
    return path


def run(cmd, expect=None, allow=None, cwd=ROOT):
    allowed = set()
    if expect is not None:
        allowed.add(expect)
    if allow:
        allowed.update(allow)
    cp = subprocess.run([str(x) for x in cmd], cwd=cwd, text=True,
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                        env=os.environ.copy())
    if expect is not None and cp.returncode not in allowed:
        say(f"$ {shlex.join(str(x) for x in cmd)}")
        if cp.stdout:
            say(cp.stdout.rstrip("\n"))
        if cp.stderr:
            say(cp.stderr.rstrip("\n"))
        sys.exit(f"command failed: exit={cp.returncode}, expected={sorted(allowed)}")
    return cp


def show(cmd, expect=None, allow=None, label=None):
    if label:
        say(label)
    say(f"$ {shlex.join(str(x) for x in cmd)}")
    cp = run(cmd, expect=expect, allow=allow)
    if cp.stdout:
        say(cp.stdout.rstrip("\n"))
    if cp.stderr:
        say(cp.stderr.rstrip("\n"))
    say(f"exit={cp.returncode}")
    return cp


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_free_bytes(text):
    for line in text.splitlines():
        if "bytes free" not in line:
            continue
        before = line.split("bytes free", 1)[0]
        digits = "".join(ch for ch in before if ch.isdigit())
        if digits:
            return int(digits)
    raise RuntimeError(f"no bytes-free line in mdir output:\n{text}")


def check_contains(text, needles, row):
    for needle in needles:
        if needle not in text:
            sys.exit(f"row {row}: missing expected output line: {needle!r}")


def tool_versions():
    mcopy = run(["mcopy", "--version"])
    mtools_version = mcopy.stdout.splitlines()[0] if mcopy.stdout else "unknown"
    mkfs_help = run(["mkfs.vfat", "-h"], allow={0, 1})
    mkfs_version = ""
    for line in (mkfs_help.stdout + "\n" + mkfs_help.stderr).splitlines():
        if line.strip().startswith("mkfs.fat"):
            mkfs_version = line.strip()
    return (mkfs_version or "mkfs.fat (version printed by mkfs.vfat)", mtools_version)


def make_volume(work, name, size, row, tools):
    img = work / name
    rel = str(img.relative_to(ROOT))
    show(["truncate", "-s", size, rel], expect=0)
    cp = show(["mkfs.vfat", "-F", "12", "-s", "1", "-n", "VORAFAT", rel], expect=0)
    if "mkfs.fat" in cp.stdout:
        tools["mkfs_version"] = cp.stdout.strip().splitlines()[-1]
    return img, rel


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--driver", default="build/test_persist_update_fat")
    parser.add_argument("--work", default="build/fat-evidence")
    parser.add_argument("--transcript", default=None)
    args = parser.parse_args()

    for tool in ("mkfs.vfat", "fsck.fat", "mcopy", "mdir", "mmd", "mmove", "mdel", "truncate", "chmod"):
        require_tool(tool)
    driver = pathlib.Path(args.driver)
    if not driver.is_absolute():
        driver = ROOT / driver
    if not driver.is_file():
        sys.exit(f"missing driver {driver}; build it with make build/test_persist_update_fat")
    driver_arg = str(driver.relative_to(ROOT)) if driver.is_relative_to(ROOT) else str(driver)

    work = pathlib.Path(args.work)
    if not work.is_absolute():
        work = ROOT / work
    if work.exists():
        shutil.rmtree(work)
    (work / "tmp").mkdir(parents=True)
    work_rel = str(work.relative_to(ROOT)) if work.is_relative_to(ROOT) else str(work)
    tmp_rel = f"{work_rel}/tmp"

    mkfs_version, mtools_version = tool_versions()
    tools = {"mkfs_version": mkfs_version, "fsck_version": "fsck.fat (from fsck.fat -n output)"}
    say("VORAMNIA PERSISTENT UPDATE REAL FAT EVIDENCE")
    say(f"mkfs_tool={shutil.which('mkfs.vfat')}")
    say(f"mtools_tool={shutil.which('mcopy')}")
    say(f"fsck_tool={shutil.which('fsck.fat')}")
    say(f"mtools_version={mtools_version}")
    say("driver=%s" % driver_arg)
    say()

    def run_fsck(image_rel):
        cp = show(["fsck.fat", "-n", image_rel], expect=0)
        for line in cp.stdout.splitlines():
            if line.strip().startswith("fsck.fat"):
                tools["fsck_version"] = line.strip()
        return cp

    def drv(*drv_args, expect=0, show_cmd=True):
        cmd = [driver_arg, *map(str, drv_args)]
        if show_cmd:
            say(f"$ {shlex.join(cmd)}")
        cp = run(cmd, expect=expect)
        if cp.stdout:
            say(cp.stdout.rstrip("\n"))
        if cp.stderr:
            say(cp.stderr.rstrip("\n"))
        if show_cmd:
            say(f"exit={cp.returncode}")
        return cp

    results = []

    # ROW 1
    say("=== ROW 1: dry run on writable FAT volume ===")
    row1, row1_rel = make_volume(work, "row1.img", "1M", 1, tools)
    drv("prepare", row1_rel, tmp_rel)
    drv("stage-new", row1_rel, tmp_rel)
    before = sha256_file(row1)
    cmd = [driver_arg, "dry-run", row1_rel, tmp_rel]
    say(f"$ {shlex.join(cmd)}")
    cp = run(cmd, expect=0)
    out = cp.stdout + cp.stderr
    say(out.rstrip("\n"))
    say(f"exit={cp.returncode}")
    after = sha256_file(row1)
    say(f"image_sha256_before={before}")
    say(f"image_sha256_after={after}")
    say(f"image_unchanged={'YES' if before == after else 'NO'}")
    check_contains(out, ["VORAMNIA PERSISTENT UPDATE DRY RUN",
                         "step 1 check staging writable: OK",
                         "step 14 would write marker VORAMNIA/STAGING/APPLIED.MKR: NOT DONE (dry run)",
                         "result: READY (no files changed)"], 1)
    if before != after:
        sys.exit("row 1: dry run changed the FAT image")
    run_fsck(row1_rel)
    say("expected_success_line=result: READY (no files changed); note=the code does not print result: OK")
    say("claim=tested on a real FAT volume: dry run is read-only and leaves the FAT image byte-identical")
    say("row_result=PASS")
    say()
    results.append(("1 dry run writable", "PASS", "read-only, image byte-identical"))

    # ROW 2
    say("=== ROW 2: dry run on read-only FAT volume ===")
    row2, row2_rel = make_volume(work, "row2.img", "1M", 2, tools)
    drv("prepare", row2_rel, tmp_rel)
    drv("stage-new", row2_rel, tmp_rel)
    show(["chmod", "0444", row2_rel], expect=0)
    before = sha256_file(row2)
    cmd = [driver_arg, "dry-run", row2_rel, tmp_rel]
    say(f"$ {shlex.join(cmd)}")
    cp = run(cmd, expect=1)
    out = cp.stdout + cp.stderr
    say(out.rstrip("\n"))
    say(f"exit={cp.returncode}")
    after = sha256_file(row2)
    say(f"image_sha256_before={before}")
    say(f"image_sha256_after={after}")
    say(f"image_unchanged={'YES' if before == after else 'NO'}")
    check_contains(out, ["step 1 check staging writable: FAILED PU_STAGING_READ_ONLY",
                         "blocker=staging read-only",
                         "result: BLOCKED (no files changed)"], 2)
    if before != after:
        sys.exit("row 2: read-only dry run changed the FAT image")
    run_fsck(row2_rel)
    say("claim=tested on a real FAT volume: read-only volume (image mode 0444) blocks dry run with PU_STAGING_READ_ONLY and no change")
    say("row_result=PASS")
    say()
    results.append(("2 dry run read-only", "PASS", "PU_STAGING_READ_ONLY, image byte-identical"))

    # ROW 3
    say("=== ROW 3: full signed update on writable FAT volume ===")
    row3, row3_rel = make_volume(work, "row3.img", "1M", 3, tools)
    drv("prepare", row3_rel, tmp_rel)
    drv("stage-new", row3_rel, tmp_rel)
    cp = drv("apply-and-boot", row3_rel, tmp_rel)
    out = cp.stdout + cp.stderr
    check_contains(out, ["apply=PU_APPLIED",
                         "pst_after_apply=NEW file=VORAMNIA/STAGING/BOOTX64.EFI.PST",
                         "boot=PU_OK",
                         "selfcheck=PU_SC_REMOVED_PREV",
                         "target=NEW marker=MATCH",
                         "pst_after_boot=REMOVED_ORPHAN",
                         "format=2",
                         "status=PU_OK",
                         "boot_log_parse=OK slots=5 slot_format=1",
                         "seq=5 code=PU_OK"], 3)
    run_fsck(row3_rel)
    say("claim=tested on a real FAT volume: full apply+boot gives PU_OK, the new PST exists after apply, BOOT.RPT is format=2, and BOOT.LOG parses; a clean boot removes the orphan PST and PREV")
    say("row_result=PASS")
    say()
    results.append(("3 full signed update", "PASS", "PU_OK, new PST after apply, format=2 report, valid log"))

    # ROW 4
    say("=== ROW 4: rollback request on the same FAT volume ===")
    say(f"volume={row3_rel} (same FAT volume as row 3, after the row 3 PU_OK boot)")
    cp = drv("rollback-on-same-volume", row3_rel, tmp_rel)
    out = cp.stdout + cp.stderr
    check_contains(out, ["apply=PU_APPLIED",
                         "backup_payload=ROW3_TARGET",
                         "rollback_request=WRITTEN target=ROW3_TARGET",
                         "boot=PU_ROLLED_BACK",
                         "selfcheck=PU_SC_KEPT_PREV_IN_USE",
                         "target_restored=BYTE_IDENTICAL bytes=304",
                         "prev_bin_matches_restored_target=BYTE_IDENTICAL bytes=304",
                         "rollback_req=REMOVED pst=REMOVED prev_bin=PRESENT",
                         "status=PU_ROLLED_BACK"], 4)
    run_fsck(row3_rel)
    say("claim=tested on a real FAT volume: rollback request gives PU_ROLLED_BACK and restores PREV.BIN byte for byte")
    say("row_result=PASS")
    say()
    results.append(("4 rollback same volume", "PASS", "PU_ROLLED_BACK, PREV.BIN byte-identical"))

    # ROW 5
    say("=== ROW 5: full FAT volume ===")
    row5, row5_rel = make_volume(work, "row5.img", "512K", 5, tools)
    drv("prepare", row5_rel, tmp_rel)
    drv("stage-new", row5_rel, tmp_rel)
    mdir = show(["mdir", "-i", row5_rel, "::/"], expect=0)
    free_before = parse_free_bytes(mdir.stdout)
    say(f"free_bytes_before_fill={free_before}")
    filler = f"{work_rel}/filler.bin"
    show(["truncate", "-s", str(free_before), filler], expect=0)
    show(["mcopy", "-i", row5_rel, filler, "::/FILLER.BIN"], expect=0)
    mdir_after = show(["mdir", "-i", row5_rel, "::/"], expect=0)
    free_after = parse_free_bytes(mdir_after.stdout)
    say(f"free_bytes_after_fill={free_after}")
    if free_after != 0:
        sys.exit(f"row 5: expected 0 free bytes, got {free_after}")
    cp = drv("apply-full", row5_rel, tmp_rel)
    out = cp.stdout + cp.stderr
    check_contains(out, ["free_bytes=0",
                         "apply=PU_NO_SPACE",
                         "target=BYTE_IDENTICAL bytes=304",
                         "target_temp=ABSENT prev_bin=ABSENT marker=OLD PST=INTACT"], 5)
    show(["mdir", "-i", row5_rel, "::/VORAMNIA/INCOMING"], expect=0)
    show(["mdir", "-i", row5_rel, "::/VORAMNIA/STAGING"], expect=0)
    run_fsck(row5_rel)
    say("claim=tested on a real FAT volume: full FAT volume returns PU_NO_SPACE with target unchanged and no partial temp or backup file")
    say("row_result=PASS")
    say()
    results.append(("5 full volume", "PASS", "PU_NO_SPACE, no partial file"))

    # ROW 6
    say("=== ROW 6: unexpected extra file in STAGING ===")
    row6, row6_rel = make_volume(work, "row6.img", "1M", 6, tools)
    drv("prepare", row6_rel, tmp_rel)
    extra = work / "extra.txt"
    extra.write_bytes(b"extra\n")
    extra_rel = str(extra.relative_to(ROOT))
    say(f"$ printf 'extra\\n' > {shlex.quote(extra_rel)}")
    show(["mcopy", "-i", row6_rel, extra_rel, "::/VORAMNIA/STAGING/EXTRA.TXT"], expect=0)
    cp = drv("boot-unexpected", row6_rel, tmp_rel)
    out = cp.stdout + cp.stderr
    check_contains(out, ["boot=PU_OK",
                         "selfcheck=PU_SC_UNEXPECTED_FILE",
                         "selfcheck_named_file=EXTRA.TXT",
                         "unexpected=EXTRA.TXT",
                         "detail=unexpected=EXTRA.TXT",
                         "extra_file=LEFT_ALONE bytes=6"], 6)
    show(["mdir", "-i", row6_rel, "::/VORAMNIA/STAGING"], expect=0)
    run_fsck(row6_rel)
    say("claim=tested on a real FAT volume: self-check names EXTRA.TXT in BOOT.RPT and BOOT.LOG and leaves the file alone")
    say("row_result=PASS")
    say()
    results.append(("6 unexpected extra file", "PASS", "self-check names EXTRA.TXT"))

    say("SUMMARY")
    for row, result, note in results:
        say(f"row {row}: {result} - {note}")
    say(f"mkfs_version={tools['mkfs_version']}")
    say(f"mtools_version={mtools_version}")
    say(f"fsck_version={tools['fsck_version']}")
    if args.transcript:
        pathlib.Path(args.transcript).write_text("\n".join(TRANSCRIPT) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
