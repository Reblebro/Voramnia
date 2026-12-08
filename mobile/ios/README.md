# Voramnia Mobile 0.1.1 · iPhone source preview

Voramnia Mobile is a native SwiftUI workspace **running inside stock iOS**.
It is not a port of the Voramnia kernel, firmware, or a replacement for iOS.
There are no entitlements, unsigned executable loading, jailbreak dependencies,
or changes to a phone's boot chain. It cannot run another app's APK or IPA, or
Voramnia's x86-64 native programs.

## What is here

- An Omnivareth Deep Field home screen with a low-light starfield and an integrated
  Settings panel. Stardust is a persistent preference.
- A private scratchpad with an explicit Save and atomic local storage. There is no
  account or network sync. Storage is scoped to this app; deleting it can remove
  the note. Save before closing the panel. The Backup section exports your
  last saved UTF-8 text to Files. Restoring a backup requires explicit
  confirmation before it replaces your note or discards unsaved edits.
- A read-only picker for user-selected UTF-8 text and JSON up to 256 KiB.
  The app never overwrites the original. It does not validate JSON content.
- Settings → Software Update → Check for Updates looks at up to 100 public
  release records in Reblebro/Voramnia. Only released `mobile-vMAJOR.MINOR.PATCH`
  tags participate; the check ignores desktop releases and drafts. The link
  opens the official GitHub release page. There is no background check, app
  binary updater, automatic install, or promise that a release exists.

## Build and test

On a Mac with Xcode supporting the iPhone's installed iOS version and
[XcodeGen](https://github.com/yonaskolb/XcodeGen):

```sh
cd mobile/ios
swift test --package-path Core
xcodegen generate
open VoramniaMobile.xcodeproj
```

Pick the **VoramniaMobile** scheme, select an iPhone simulator and Run.
For a physical iPhone, connect it, select it as the run destination, choose
your Apple Account team in Signing & Capabilities, and follow Xcode's
Developer Mode instructions. If provisioning reports a bundle-ID
conflict, use an identifier unique to your team and keep it unchanged for
future installs. Install updated builds over the existing app with the same
team and bundle ID to retain its data; don't uninstall first. Apple's free
Personal Team requires periodic reprovisioning (normally after seven days).
An unsigned CI compile, if available, is not an installable IPA.

The CI workflow compiles an unsigned physical-device target and uses a
fresh iPhone simulator to install the exact 0.1.0 build, seed a note in its
data container, upgrade to 0.1.1 without uninstalling, and check that the
bytes are unchanged and the note appears in the new UI. It then tests
saving and reopening a note, the Settings toggle, and the Files entry
point. The upgrade script uses Apple's simulator tools. A simulator result
is not physical-device verification. Core tests don't require macOS.

## Handoff for Lilly / SOQA

This is additive mobile source, separate from the desktop kernel and your
ThinkPad review branch. Please review Apple-device deployment and update
boundaries without merging or changing the desktop track. For the first
device gate, verify Notes across relaunch and same-team upgrade, Files read-only
access from the system picker, Settings persistence, and a valid mobile
release link. Treat the OS work and this app preview as separate deployables.
Don't reuse desktop tags for the phone or call the link-based update check
an installer. Review is pending.
