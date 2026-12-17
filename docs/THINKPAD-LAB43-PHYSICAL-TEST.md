# Lab 43 physical test checklist (8265 model active-join fixes build)

Candidate: `/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/lab43-8265-model-candidate`

- `voramnia.img` SHA-256: `aaf6d3c95aa8694df44d4684a82b08b36b7872c7b4cb65098cb45e36f4d844ad` (69206016 bytes)
- `EFI/BOOT/BOOTX64.EFI` SHA-256: `a2768262fe515a3c428e711f985a40e4a55ce4cc1ad3a29d13b3e412049d1f83` (354816 bytes)
- `VORAMNIA/FW8265.BIN` SHA-256: `1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56` (2432528 bytes)

**Superseded candidates (do not use for physical URL tests):**
- `lab43-failure-audit-candidate` (`voramnia.img` `28295493b533f0fd0fd7704626fe598bd07677d9eac0e9c01397659865acb0a0`, `EFI/BOOT/BOOTX64.EFI` `5737aa245bf68476e91e5e3382f80cab1d42b82288bc0106101f21c4ce4883bb`) is superseded by this candidate for the 8265 model active-join fixes.
- `lab43-url-audit-candidate` (`voramnia.img` `c7ccf4b373974e7a662f70530838bb9ec4bd2077c98be1fd5b12a3b5dbf160d9`, `EFI/BOOT/BOOTX64.EFI` `fb93eeec801a3c2b57e9069969d40084c01e24108feaa1952531f02bd60ea590`) is superseded by this candidate.
- `lab43-url-candidate` (`voramnia.img` `f2e279dbf47911f14a968fc533ad8ad2113f004088cd8ec82a911f8ceaf2c266`, `EFI/BOOT/BOOTX64.EFI` `d34f191910f803dc845fbf3201effacf8c46c8ec699058deb665d210a6e9c1b1`) is superseded by this candidate.

This build includes the host-test-only Intel 8265 model active-join fixes. The model results are off-device only; physical ThinkPad join, USB writes, apply, and boot remain unverified until the owner runs this checklist.

**Use one dedicated spare USB drive. This erases that spare drive. Never write to the internal disk or the managed Trial 10 recovery USB. Keep the managed Trial 10 recovery USB untouched as the fallback.**

This build reads an optional `VORAMNIA/UPDATE.URL` text file at boot. If the file is absent, it uses the compiled fallback `http://192.168.1.10:8080/voramnia/`. The file sets only the manual fetch base URL. It never starts a fetch. The owner must still press **W**, enter local Wi-Fi credentials, and press **F** twice.

`UPDATE.URL` rules:

- One line only. An optional final LF or CRLF is accepted. The URL must be 1 to 255 characters. A trailing slash on the base path is optional; the fetch code adds `/` if it is missing.
- Only lowercase `http://` is accepted. Lowercase `https://` is refused as `HTTPS NOT AVAILABLE - REFUSED`; any other scheme or uppercase text is refused as `UPDATE URL INVALID - REFUSED`.
- A malformed, multi-line, CR-only, BOM, non-ASCII, embedded-NUL, query, fragment, user-info, empty, oversized, directory, or unreadable value is refused as `UPDATE URL INVALID - REFUSED`.
- If `VORAMNIA/UPDATE.URL` is present and bad, or the update store cannot be opened or read, the build refuses it and does not silently use the compiled fallback.
- The URL is read only. It never starts a fetch or writes to the USB.

This audited build keeps the same manual-only behavior and rollback path. Off-device tests and the 15-scenario OVMF gate cover server down, connection refused, timeout, slow and partial responses, truncated manifest and signature, wrong payload size, bad SHA-256, wrong PE, zero signature, bad version, missing `FW8265.BIN`, wrong firmware size, full or failing USB writes, read-only `UPDATE.URL`, corrupted or partial staged files, repeated **F** and repeated apply, and power loss between stage and apply or between apply and reboot. Every refusal leaves the active image and the factory Trial 10 copy unchanged and never starts an automatic fetch. If a fetch fails, expect a truthful detail and J code:

- Connection reset: `UPDATE TCP FAILED`, `J=1B00070300`.
- Timeout: `UPDATE FETCH TIMED OUT`, `J=1B00080700`.
- Truncated or invalid HTTP response: `UPDATE HTTP RESPONSE INVALID`, `J=1B000C0700`.
- Staging or apply with no free space: `NOT ENOUGH FREE SPACE - REFUSED`, `J=1B000D0B00` after a fetch or `J=00000D0B00` before card access.
- Storage read or write failure: `STORAGE READ OR WRITE FAILED`, `J=1B000D0100`.
- Bad or zero signature: `BAD SIGNATURE - REFUSED`. Wrong PE: `NOT AN X64 UEFI APP - REFUSED`. Wrong hash: `WRONG PACKAGE HASH - REFUSED`. Wrong size: `WRONG PACKAGE SIZE - REFUSED`. Bad version: `PACKAGE NOT NEWER THAN ACTIVE BUILD - REFUSED`.
- Missing or bad `FW8265.BIN`: `8265 FIRMWARE MISSING OR HASH FAILED ON THIS USB. NOTHING FETCHED.` before credential entry. A wrong-size firmware file is refused in the same way.

The candidate `USB-LAYOUT` is a base test layout with throwaway keys and no `UPDATE.URL`. For the local server fetch test, use the fresh test layout from `tools/omnivareth_update_server.py generate`. That layout has throwaway keys that match the package served by the local test server. Private test keys are deleted and real owner keys are never used.

## 1. Find the spare USB

```sh
lsblk -o NAME,SIZE,MODEL,TRAN,MOUNTPOINTS
```

Pick only the spare USB whole disk, for example `/dev/sdb` (`TRAN=usb`, correct size and model). Do not pick the Pop!_OS disk, the internal disk, or the managed Trial 10 recovery USB. Unmount the spare USB before `dd`.

## 2. Generate the local test update kit on the laptop

Set `SERVER_IP` to the chosen LAN IPv4 address of the server device. The server device must be another computer on the same LAN and must stay on while the ThinkPad reboots. A second laptop qualifies. Do not run the server on the same ThinkPad that will boot the test USB, because the server stops when that ThinkPad reboots.

```sh
CAND=/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/lab43-8265-model-candidate
TOOLS=/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/Voramnia/tools
SERVER_IP=192.168.1.50
rm -rf /tmp/vora-fetch-kit
python3 "$TOOLS/omnivareth_update_server.py" generate \
  --base-layout "$CAND/USB-LAYOUT/VORAMNIA" \
  --payload "$CAND/EFI/BOOT/BOOTX64.EFI" \
  --version 12 --host "$SERVER_IP" --port 8080 \
  --out /tmp/vora-fetch-kit
```

The tool prints the exact line to use:

```
UPDATE.URL=http://192.168.1.50:8080/voramnia/
```

Use the real `SERVER_IP` value that you set. The tool creates `/tmp/vora-fetch-kit/layout/VORAMNIA`, `/tmp/vora-fetch-kit/site/voramnia/`, and `/tmp/vora-fetch-kit/UPDATE.URL`. It uses fresh throwaway test keys, verifies the signed bundles, and deletes the private test keys. It appends a test marker to the fixed EFI and signs version 12. Version 12 has a different SHA-256 than active version 11.

## 3. Start the test server on the other LAN device

Copy the small server site and the server script to the server device. Replace `user` and `192.168.1.50` with the real account and address:

```sh
scp -r /tmp/vora-fetch-kit/site "$TOOLS/omnivareth_update_server.py" user@192.168.1.50:/tmp/
```

On the server device, run:

```sh
python3 /tmp/omnivareth_update_server.py serve \
  --site /tmp/site --host 192.168.1.50 --port 8080
```

Expect the same line `UPDATE.URL=http://192.168.1.50:8080/voramnia/`. Keep this server running until the ThinkPad fetch finishes. If a firewall is enabled on the server device, allow TCP port 8080. The server uses plain HTTP only. It serves only `manifest.bin`, `manifest.sig`, and `BOOTX64.EFI` under `/voramnia/`. It refuses symlinked or non-regular site files, missing/oversized files, and malformed or tampered packages before it starts.

If the laptop itself stays on and is a separate machine from the ThinkPad under test, you can run the same `serve` command on that laptop with its LAN IP and skip `scp`. Check reachability from the laptop before booting the ThinkPad:

```sh
curl -fsS "http://192.168.1.50:8080/voramnia/manifest.bin" -o /tmp/vora-manifest.bin
wc -c /tmp/vora-manifest.bin
rm -f /tmp/vora-manifest.bin
```

Expect `48`. Replace the URL with the printed URL if you changed the host or port.

## 4. Write the candidate image to the spare USB

```sh
CAND=/home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/lab43-8265-model-candidate
sha256sum "$CAND/voramnia.img"
sudo dd if="$CAND/voramnia.img" of=/dev/sdX bs=4M conv=fsync status=progress
sync
```

Replace `/dev/sdX` with the spare USB whole disk only, for example `/dev/sdb`. Do not use `/dev/sdX1` for `dd`.

## 5. Copy the server test layout, UPDATE.URL, and firmware

```sh
sudo mkdir -p /mnt/vora
sudo mount /dev/sdX1 /mnt/vora
sudo rm -rf /mnt/vora/VORAMNIA
sudo cp -a /tmp/vora-fetch-kit/layout/VORAMNIA /mnt/vora/
sudo install -m 0644 /tmp/vora-fetch-kit/UPDATE.URL /mnt/vora/VORAMNIA/UPDATE.URL
curl -fL --proto '=https' --tlsv1.2 \
  https://raw.githubusercontent.com/LibreELEC/iwlwifi-firmware/master/firmware/iwlwifi-8265-36.ucode \
  -o /tmp/iwlwifi-8265-36.ucode
sudo install -m 0644 /tmp/iwlwifi-8265-36.ucode /mnt/vora/VORAMNIA/FW8265.BIN
rm -f /tmp/iwlwifi-8265-36.ucode
```

To set `UPDATE.URL` by hand instead of copying the generated file, use:

```sh
printf '%s\n' 'http://192.168.1.50:8080/voramnia/' | sudo tee /mnt/vora/VORAMNIA/UPDATE.URL
```

Use the exact URL printed by the server tool.

## 6. Check and unmount

```sh
cd /mnt/vora
sha256sum EFI/BOOT/BOOTX64.EFI VORAMNIA/FW8265.BIN
cat VORAMNIA/UPDATE.URL
sync
sudo umount /mnt/vora
```

Expect EFI `a2768262fe515a3c428e711f985a40e4a55ce4cc1ad3a29d13b3e412049d1f83`, firmware `1336afcd028ed094d1fe33893c84c273bb5711be52970040344a75a12f276d56`, and the exact `http://.../voramnia/` URL. Do not run `$CAND/USB-LAYOUT.sha256` against the generated server layout: that layout has fresh test keys and signatures. The candidate `USB-LAYOUT.sha256` is for the base candidate layout only.

## 7. Boot and run the manual fetch test

1. Reconnect the spare USB. Restart. Press **F12** at the ThinkPad logo and select the spare USB for one-time boot. Leave Secure Boot and firmware settings unchanged. Do not select the internal disk or managed Trial 10 USB.
2. Expect the boot menu:
   - `Voramnia WIFI LAB 43 - manual signed update`
   - `W: Wi-Fi fetch signed update (stage on USB, then apply)`
3. Press **W**. Expect:
   - `8265 firmware verified from this USB.`
   - `Signed update state snapshotted for native fetch.`
   - `ACTIVE 11  FACTORY 10  CANDIDATE 0`
   - `NO INCOMING PACKAGE`
   - `F: FETCH SIGNED UPDATE OVER WI-FI (STAGE ON THIS USB)`
4. Press **F**. Type the local Wi-Fi SSID, press Enter, type the WPA2 password, press Enter. At `F: FETCH AND VERIFY SIGNED UPDATE OVER WI-FI`, press **F** to start. **Enter** or **ESC** cancels without network.
5. Read the report. The line format is `VORA-INIT6 T=43 ...` (79 characters).
   - `T=43` is the Lab 43 report type.
   - `J` is 10 hex digits: join stage (2), join error (2), update status (2), update stage (2), emergency (1), route (1). Normal success/stage shows `J=1B00031000`: join stage `1B` done, join error `00`, update status `03` (`WU_STAGED`), update stage `10` (`SU_STAGED`), emergency/route `00`.
   - On a successful join and stage, expect `P=10` (PCI ready), `D=01` (DMA identity verified), `J=1B00031000`, detail `SIGNED PACKAGE STAGED ON USB`, note `USB STAGE / ACTIVE UNCHANGED`, and `Signed package staged on this USB. Press A, then Y, to apply. Factory Trial 10 is unchanged.` Other `L`, `A`, `R`, `C`, `X`, `F`, `E`, `H` fields show the actual run counters and stages and can vary.
   - OVMF no-card result for reference is `VORA-INIT6 T=43 P=01 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000000000`, detail `NO UPDATE ACTION`. The real ThinkPad shows a different `P` value when PCI is ready.
   - If the URL override is lowercase `https://...`, manual **F** refuses before card access. Expect `VORA-INIT6 T=43 P=00 D=00 L=00 A=00 R=00 C=00 X=00 F=00 E=00 H=00 J=0000050100`, detail `HTTPS NOT AVAILABLE - REFUSED`, and `Nothing changed the active boot file or factory copy.`
   - If the URL override is malformed, uppercase, a directory, unreadable, or oversized, manual **F** refuses before card access. Expect `J=0000040100`, detail `UPDATE URL INVALID - REFUSED`, and `Nothing changed the active boot file or factory copy.`
   - If the URL is valid but the server is down, the join/fetch fails with a detail such as `UPDATE HOST DNS FAILED`, `UPDATE TCP FAILED`, `UPDATE FETCH TIMED OUT`, or `UPDATE HTTP STATUS REFUSED`. Nothing is written to the USB.
   - If `UPDATE.URL` is absent, the compiled fallback `http://192.168.1.10:8080/voramnia/` is used. With no server at that address, the fetch fails and writes nothing.
   - If `DMA QUARANTINE - POWER OFF` or `DMA STOP UNCERTAIN. POWER OFF REQUIRED. NO USB WRITE.` shows, power off immediately.
6. To apply the staged version 12 package, press **A**, then **Y**. Expect `SIGNED UPDATE APPLIED. POWER OFF TO BOOT IT.` and `ACTIVE BOOT FILE CHANGED. POWER OFF TO BOOT IT.` Power off. Reconnect and boot the spare USB. Press **W** and expect `ACTIVE 12  FACTORY 10`. This confirms the fetched version 12 package is active. Do not press **A** without a staged package; expect `No verified staged package. Press F first.`

## 8. Restore Trial 10 and fallback

- In the Lab 43 W screen, press **R**, then **Y**. Expect `FACTORY TRIAL 10 RECOVERY RESTORED` and `ACTIVE BOOT FILE CHANGED. POWER OFF TO BOOT IT.` Power off, then boot the spare USB. Expect `Voramnia USB Trial 10 - no disk writes`. Any other confirm key shows `Restore canceled. Nothing changed.` This restores the signed Trial 10 test copy on the spare USB.
- If the spare USB fails or will not boot: power off, remove the spare USB, then boot the untouched managed Trial 10 recovery USB with F12 or boot Pop!_OS normally. Never write the candidate image or test layout to the managed Trial 10 recovery USB or internal disk.
- To repair the managed Trial 10 USB boot file from Pop!_OS, unplug the spare USB, mount the managed USB, then run `python3 /home/axlfrezen/.freebuff/worktrees/b1b1ea5c/77823a65ae0d82bb0224543d23cf27cf2363669762e4262e/Voramnia/tools/thinkpad_restore10.py` in a normal terminal and type `RESTORE TRIAL 10` only if needed.

## 9. Stop and clean up the test server

Stop the server with **Ctrl-C** on the server device. Remove temporary files:

```sh
rm -rf /tmp/vora-fetch-kit /tmp/site /tmp/omnivareth_update_server.py
```

Run this on the machine that holds each path. Delete the generated test layout and throwaway keys from the spare USB when the test is complete, or keep the spare USB only for test use.
