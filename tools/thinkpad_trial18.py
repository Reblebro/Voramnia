#!/usr/bin/env python3
"""Apply the signed installable PCIe diagnostic trial to a verified Trial 17 USB."""
from thinkpad_trial14 import main
from trial18_pin import EFI, KEY, PREVIOUS

if __name__ == "__main__":
    main(KEY, EFI, prior=17, target=18, prior_efi_hash=PREVIOUS)
