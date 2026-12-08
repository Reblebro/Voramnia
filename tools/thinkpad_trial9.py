#!/usr/bin/env python3
"""Inspect or explicitly apply the signed Trial 9 ThinkPad USB update."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=8, target=9,
         key_hash="d422ef5b1a12b96c9ff1a32a03b41b438f220a0fe0926cdf701928c5900df175",
         efi_hash="7d62893ef3d6d6f1ec387947fe96ff13f24c03765aa8fca2074918965c85d337")
