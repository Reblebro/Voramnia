#!/usr/bin/env python3
"""Apply the signed Trial 16 Intel 8265 startup and fault checks."""
from thinkpad_trial14 import main
from trial16_pin import KEY, EFI

if __name__ == "__main__":
    main(KEY, EFI, prior=15, target=16)
