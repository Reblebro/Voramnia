#!/usr/bin/env python3
"""Inspect or apply the signed Trial 12 native 8265 test from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=11, target=12,
         key_hash="00fd06136f1036565aa661cf6a38deba2a5d89853d472e9212eeeef01edefd4e",
         efi_hash="5e50c0dd94635e327a464b03d75f19c86404fe9904dd65a1bd3c254b7d0c472c")
