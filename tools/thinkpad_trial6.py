#!/usr/bin/env python3
"""Inspect or explicitly apply the fixed, signed Trial 6 input test from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=5, target=6,
         key_hash="6300da8d931ed4e8ce20af07e011df321d96ace3bf77daadd4c76891681cb3cf",
         efi_hash="a3cfe7182d1a5dcc771447e1d3b21c89f9ceb6c9e5fd7b478abe861b87085372")
