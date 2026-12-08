#!/usr/bin/env python3
"""Inspect or explicitly apply the signed Trial 10 offline Wi-Fi report update."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=9, target=10,
         key_hash="a823231f2d5ee67b4fd3642ffe82965a8b65c4f581daaafe0063ffb16c2d8690",
         efi_hash="7afefa3454c23971aa272c28a32657bcbb55408ffc10723ea4ec0cd4cbdf102f")
