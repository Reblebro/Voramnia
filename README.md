# Voramnia

An original x86-64 UEFI operating system and future home of Naroth.

Experimental source. Build: `make test`. Disposable VM storage variant: `make VM_STORAGE=1 test`. Guest gate: `python3 tools/sovereignty_gate.py` with QEMU and matching OVMF firmware. Do not install onto a physical device. Guest execution and persistence are not verified yet.

### Desktop integration candidate

Settings opens inside the desktop via the top bar or F3. Esc closes it; F4 requests an update check while Settings is open. The manual-only policy is displayed and no automatic or network updater is present. A check reports that networking is unavailable; no download, install, rollback, or version lookup is simulated. The original deterministic dark starfield is rendered with clipped updates. Linux ELF and Windows PE application compatibility are not implemented by this change. This branch is based on the hosted Sovereignty checkpoint, not the newer unpublished user-execution work; reconcile before merging. Guest boot verification is required.
