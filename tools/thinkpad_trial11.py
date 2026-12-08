#!/usr/bin/env python3
"""Inspect or apply the signed Trial 11 recovery chooser from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=10, target=11,
         key_hash="a6b0049d704533e5fd921efe93fd2d5091789d23a8516b45db673aa8193532d1",
         efi_hash="48b492c71b10a5cd842865291ee8bafb221a76e11b6821175317ed5efdb2a741")
