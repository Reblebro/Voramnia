#!/usr/bin/env python3
"""Inspect or explicitly apply the fixed, signed Trial 8 diagnostic from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=7, target=8,
         key_hash="d2c487f0dbd297a0894b2bc559c9db1969ff1b8ee0ca0285c387f14f10f98a42",
         efi_hash="392169a77ddcbf460edd463a4f182f0e7a7bc6a5f7ed841d02a53ba74fcaeaaa")
