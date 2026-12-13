# Bundled native Moros review

Moros is compiled into the OS image. Open the desktop MOROS top-bar control or F8. No separate app installation.

Moros source 25f3e65c8105b3adcef43eb4877b6d9694618f57; review baseline 97f9368f597f6b4abdde52e0c4c262f9f2a52b8754081c9a3c74c71260fc8799. Upstream validation: https://github.com/Reblebro/Moros/actions/runs/49064958562

This branch is an older desktop review baseline, not the current Wi-Fi/hardware lab. Do not overwrite newer hardware work with it. Port the integration forward after review of native storage and input interfaces. Physical storage is not enabled. VM-only preference and library tests use isolated virtual storage. Real game launch/import providers are not wired. The owner-approved Moros, Aether and Naroth PNGs are mandatory build assets with checked SHA-256 hashes. The Moros 64px desktop tile opens the built-in launcher. Other applications still use their existing placeholders until their approved assets exist.

## Voramnia Appearance Studio
Eight whole-desktop presets, independent palette, wallpaper, 32–128px integer icon size, framed/bare icons, labels and label font size. Drafts preview immediately; Apply commits, close asks Apply/Discard/Keep Editing. Lock chunks and mix unlocked chunks. F2 saves the committed appearance in previously reserved bytes of the layout journal when virtual storage is available; old records default to Cosmic. Original asset artwork is immutable. Native file-backed replacement icons, named desktop profiles and physical-disk persistence are not yet implemented. Hardware release must retain current Wi-Fi and native storage work.

## Native Files
Built-in Files manager, F12 or desktop tile. Browse nested folders, create text files and folders, open/edit text, rename, confirm deletion, explicit F2 save. Binary storage API supports arbitrary bytes. First bounded file volume has 16 total entries and 4096 bytes per file, dual recovery banks with CRC/readback, no automatic formatting. `VORA_VM_FILES=1` accepts a preformatted 4096-sector isolated VM disk, uses only the region beyond the original 2048 sectors, and never writes its immutable volume header. Normal hardware builds expose the manager but report unavailable storage. Physical disk mounting and current hardware-lab integration remain separate acceptance milestones.

## Native NVMe lab
Explicit `VM_STORAGE=0 VORA_NVME_FILES=1` compiles the native post-ExitBootServices NVMe queue backend. It recognizes only the dedicated QEMU controller (1b36:0010), one 4096-sector 512-byte namespace, exact serial VORA-FILES-QEMU and a preformatted volume header. It never claims a physical SSD, formats media or writes sector zero. Synchronous queue operations use fixed aligned DMA pages, bounded completion waits, and disable further I/O after error. Actual QEMU cold boot validates bytes and unrelated sectors. Physical controller qualification, DMA/IOMMU handling and production filesystem capacity remain mandatory follow-on work.
