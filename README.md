# Voramnia

An original x86-64 UEFI operating system and future home of Naroth.

Experimental source. Build: `make test`. Disposable VM storage variant: `make VM_STORAGE=1 test`. Guest gate: `python3 tools/sovereignty_gate.py` with QEMU and matching OVMF firmware. Do not install onto a physical device. Guest execution and persistence are not verified yet.
