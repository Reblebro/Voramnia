#!/usr/bin/env python3
"""Inspect or apply the signed Trial 13 read-only DMA preflight from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=12, target=13,
         key_hash="657cdec1339d37dbf05e58268a6efa71a32fb598a3412d1fb87c5bb707498c2e",
         efi_hash="0013ae64bbaf8e59b61616bda31c747a7f7695777623736a0fb45723ac530d54")
