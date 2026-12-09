#!/usr/bin/env python3
"""Apply the signed Trial 15 Intel 8265 completion check from Pop!_OS."""
from thinkpad_trial14 import main
from trial15_pin import KEY, EFI

if __name__ == "__main__":
    main(KEY, EFI, prior=14, target=15)
