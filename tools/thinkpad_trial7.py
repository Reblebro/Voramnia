#!/usr/bin/env python3
"""Inspect or explicitly apply the fixed, signed Trial 7 pointer test from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=6, target=7,
         key_hash="06894f59489ef46c04138bd88b15553922d2c9c7ba03a80b37a2741be7493cff",
         efi_hash="b835cc1bcf98cef1ef130a1353194ba96a3c0582aa2953916ba3c357140d3e03")
