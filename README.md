# Voramnia

An independent experimental x86-64 operating system and future home of Naroth.

## Official distribution requirements

The Owner has designated Moros as a mandatory, native, built-in Voramnia component. The official OS must include Moros in its normal image and expose it directly from the desktop. No separate installer, Linux runtime or fallback artwork for the approved Moros, Naroth and Aether icons.

This main branch now carries the canonical native component source files, approved 64px assets, and a release-component preflight. The full integrated desktop reference is [review/moros-bundled](https://github.com/Reblebro/Voramnia/tree/review/moros-bundled). Current reference commit: `3f6ef7bac842243edc77592d586e791130891be04de48036049624a8429ad7b9`. Appearance Studio includes whole-desktop presets, independent chunks, live previews, editable icon size, and unsaved-draft confirmation.

This is **not yet the newest bootable hardware release**. The current local hardware lab source has not been synchronized into this repository. Do not replace the current Wi-Fi/storage work with the older desktop review baseline. Integrate these components into the current complete source, run `python3 tools/check_official_components.py <candidate-source>`, and pass native boot, storage and hardware acceptance before labeling or publishing a release. Keep update installation manual.

No new hardware image or release is published by this component checkpoint.
