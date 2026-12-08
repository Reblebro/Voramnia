#!/usr/bin/env python3
"""Inspect or explicitly apply the fixed, signed Trial 5 bundle from Pop!_OS."""
from thinkpad_trial4 import main

if __name__ == "__main__":
    main(prior=4, target=5,
         key_hash="5667fb023a7e9ed25a9fa017b136fc3fb1d53be9786a9602e80fc4a8a459e9f8",
         efi_hash="a728aefac985c9e31e85ef93c23a9f5aad23ed6419257bf9c828302f787f14dd")
