# Voramnia

An original x86-64 UEFI operating system and future home of Naroth.

Experimental source. Build: `make test`. Disposable VM storage variant: `make VM_STORAGE=1 test`. Guest gate: `python3 tools/sovereignty_gate.py` with QEMU and matching OVMF firmware. Do not install onto a physical device. Guest execution and persistence are not verified yet.

### Desktop integration candidate

Settings opens inside the desktop via the top bar or F3. Esc closes it; F4 requests an update check while Settings is open. The manual-only policy is displayed and no automatic or network updater is present. A check reports that networking is unavailable; no download, install, rollback, or version lookup is simulated. The original deterministic dark starfield is rendered with clipped updates. Linux ELF and Windows PE application compatibility are not implemented by this change. This branch is based on the hosted Sovereignty checkpoint, not the newer unpublished user-execution work; reconcile before merging. Guest boot verification is required.

### Desktop and compatibility follow-up

Settings now has Updates, Desktop and Applications tabs (Tab or click). Desktop allows changing the existing exact keyboard movement step, which F2 can persist using the existing VM-storage layout record. The Applications page reports implementation status, not installed apps. `app_identify_header` recognizes a restricted x86-64 ELF64 or PE32+ header profile; it does not validate full executable images, map segments, resolve dependencies or run anything. There is no file import path. No external runtime or kernel has been introduced. The prior desktop candidate passed hosted build and boot workflow 48117497553; this follow-up requires its own verification.

### Mobile compatibility foundation

Android APK and iOS IPA execution are owner requirements. The bounded `app_identify_mobile_package` routine recognizes classic ZIP directory markers for these formats, rejects unsupported multi-disk/oversized entry counts and malformed structural bounds, and never extracts or executes content. Recognition is not a validity or authenticity check. ZIP64, XAPK, split APKs, application imports, package signing verification, and mobile runtimes are not implemented. The Applications tab reports these limitations. Future Android execution requires a compatible runtime and Android APIs; future iOS execution requires compatible architecture and lawful framework/runtime implementations and valid application access. No signature or entitlement bypass is part of this design. Reuse of Nexio components requires owner authorization and source provenance review. Native protected process execution and filesystem services remain prerequisites; no third-party runtime is imported here.

### Shared compatibility preflight

The destination selector classifies recognized Linux, Windows, Android and iOS candidates without authorizing execution. The static ELF64 preflight constructs a bounded segment layout for a restricted x86-64 ET_EXEC profile: checks file ranges, memory ranges, entry placement, page congruence, nonoverlapping mappings and W^X, and rejects dynamic linking, TLS and executable stack requests. The 16-segment and 256 MiB caps are deliberate initial implementation limits. A successful result is only a proposed layout; no mapping, relocation, syscall translation, scheduling or external execution is performed. Results are not proof of authenticity. Protected native processes and a file import path are still required. Previous mobile recognition build and boot workflow 48120022197 passed; this change requires independent verification.

### Windows fixed-base preflight

`app_plan_static_pe` plans a restricted PE32+ x86-64 fixed-base executable with no nonempty data directories, page-aligned sections and bounded file/image ranges. It rejects DLLs, writable executable sections, overlapping mappings/file ranges and invalid entry points. This deliberately excludes typical imported Win32 applications, relocations, TLS, small section alignment and some valid PE section layouts. It does not map headers, allocate pages, execute code or implement Windows APIs. The output uses the same segment plan as ELF. New host regression cases include 1,536 truncated prefixes. Previous cumulative workflow 48121882763 passed; this checkpoint requires its own evidence.

### Owner-controlled update policy preflight

The integrated check button now goes through `update_gate`, a pure policy decision shared by the planned check, download, install, activation and rollback operations. The policy rejects background and node origins, missing services and missing operation-specific prerequisites. No backend is registered in this build: the real desktop check returns unavailable, and there is no network, staging, installer, restart or rollback implementation. The gate is not an authentication boundary: a future privileged service must establish owner authority, verify signed manifests and artifacts, bind evidence to the exact candidate, and recheck authorization at each action. No authorization is carried from one operation to the next. Older installed versions remain usable; no expiration mechanism is introduced. The host test enumerates 15,360 policy combinations. Prior cumulative build and boot workflow 48126136247 passed; this checkpoint requires separate verification. All changes remain on Lilly's independent review branch.

### Update manifest and artifact integrity

VORAUP01 is a fixed 64-byte experimental unsigned metadata format: 8 magic bytes, little-endian 16-bit architecture (1 x86-64, 2 ARM64), 16 reserved zero bits, three little-endian 32-bit version components, a little-endian 64-bit artifact length, and 32 SHA-256 digest bytes. The initial in-memory profile limits artifacts to 512 MiB. Parsing, version ordering, target matching and SHA-256 comparison are independent of permission to update. This format is NOT a signed envelope, and a matching digest cannot authenticate an attacker-controlled manifest. No update policy evidence is set by these helpers; trusted signature verification, file/network services and privileged transactional installation remain prerequisites. ARM64 metadata recognition is not ARM64 OS support. The new tests include three standard SHA-256 vectors and malformed manifest/changed artifact cases. No changes outside the independent Lilly review branch.
