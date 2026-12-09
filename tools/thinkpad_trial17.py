#!/usr/bin/env python3
"""Apply the signed Trial 17 Intel 8265 DMA setup update."""
from thinkpad_trial14 import main
from trial17_pin import KEY, EFI

if __name__ == "__main__":
    main(KEY, EFI, prior=16, target=17)
