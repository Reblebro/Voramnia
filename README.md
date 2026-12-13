# Voramnia

An independent experimental x86-64 operating system and future home of Naroth.

## Official distribution requirements

The Owner has designated Moros as a mandatory, native, built-in Voramnia component. The official OS must include Moros in its normal image and expose it directly from the desktop. No separate installer, Linux runtime or fallback artwork for the approved Moros, Naroth and Aether icons.

This main branch now carries the canonical native component source files, approved 64px assets, and a release-component preflight. The full integrated desktop reference is [review/moros-bundled](https://github.com/Reblebro/Voramnia/tree/review/moros-bundled). Current reference commit: `3f6ef7bac842243edc77592d586e791130891be04de48036049624a8429ad7b9`. Appearance Studio includes whole-desktop presets, independent chunks, live previews, editable icon size, and unsaved-draft confirmation.

This is **not yet the newest bootable hardware release**. The current local hardware lab source has not been synchronized into this repository. Do not replace the current Wi-Fi/storage work with the older desktop review baseline. Integrate these components into the current complete source, run `python3 tools/check_official_components.py <candidate-source>`, and pass native boot, storage and hardware acceptance before labeling or publishing a release. Keep update installation manual.

No new hardware image or release is published by this component checkpoint.

## Native file storage requirement

The Files manager and bounded native file-volume engine are required components. The first review implementation supports nested directories, create/read/write, rename and confirmed deletion, with explicit durable saves and dual recovery banks. Its isolated virtual storage is not a production physical filesystem. A hardware release must include verified persistent file storage on the supported target device. No existing partition may be automatically formatted. Current file-volume guest tests are pending.

## Project Amalgamation

The original native filesystem core combines bounded RAM caching, 64-bit extent allocation, allocation-group locality, and transactional metadata recovery. Its v1 core tests passed (3 MiB streamed file, cache, move, out-of-space rejection, torn commit recovery and data CRC detection); expanded sparse large-file validation is pending. See [AMALGAMATION.md](AMALGAMATION.md). The new on-disk format is experimental and is not yet connected to the Files application; no automatic formatting or migration. The existing native Files manager remains the required verified component. The separate native NVMe QEMU lab has passed cold-boot file persistence; physical SSD qualification remains outstanding.
