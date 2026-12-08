#!/usr/bin/env bash
# Run only against a fresh test simulator. Never select a physical phone.
set -euo pipefail

root="$(git rev-parse --show-toplevel)"
ios="$root/mobile/ios"
base=419e44875175ee61cee054cc9e27bc55a427b5e4b4afd08b7db163ad3af56468
bundle=io.omnivareth.voramnia.mobile.preview
temp="$(mktemp -d)"
sim=""
clean() {
    if [[ -n "$sim" ]]; then
        xcrun simctl shutdown "$sim" >/dev/null 2>&1 || true
        xcrun simctl delete "$sim" >/dev/null 2>&1 || true
    fi
    rm -rf "$temp"
}
trap clean EXIT
export LC_ALL=en_US.UTF-8

# Use an installed iPhone/iOS combination, but create a fresh device from it.
selection="$(xcrun simctl list -j | python3 -c '
import json, sys
data = json.load(sys.stdin)
types = {d["name"]: d["identifier"] for d in data["devicetypes"]}
def version(r):
    return tuple(int(x) for x in r.split(".iOS-")[-1].split("-"))
for runtime in sorted((r for r in data["devices"] if ".iOS-" in r),
                      key=version, reverse=True):
    for d in data["devices"][runtime]:
        if d.get("isAvailable") and d["name"].startswith("iPhone"):
            dtype = d.get("deviceTypeIdentifier") or types.get(d["name"])
            if dtype:
                print(dtype, runtime)
                sys.exit()
sys.exit("No installed iPhone simulator runtime can be tested.")
')"
read -r device runtime <<< "$selection"
sim="$(xcrun simctl create "Voramnia Upgrade ${RANDOM}" "$device" "$runtime")"
[[ "$sim" =~ ^[[:xdigit:]-]{36}$ ]]
xcrun simctl bootstatus "$sim" -b
dest="platform=iOS Simulator,id=$sim"

git -C "$root" archive "$base" mobile/ios | tar -x -C "$temp"
prev="$temp/mobile/ios"
(cd "$prev" && xcodegen generate)
xcodebuild build -project "$prev/VoramniaMobile.xcodeproj" -scheme VoramniaMobile \
    -destination "$dest" -derivedDataPath "$temp/old-build" CODE_SIGNING_ALLOWED=NO
xcodebuild build-for-testing -project "$ios/VoramniaMobile.xcodeproj" -scheme VoramniaMobile \
    -destination "$dest" -derivedDataPath "$temp/new-build" CODE_SIGNING_ALLOWED=NO

old="$temp/old-build/Build/Products/Debug-iphonesimulator/VoramniaMobile.app"
new="$temp/new-build/Build/Products/Debug-iphonesimulator/VoramniaMobile.app"
plist() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Info.plist"; }
for app in "$old" "$new"; do
    [[ "$(plist "$app" CFBundleIdentifier)" == "$bundle" ]]
done
[[ "$(plist "$old" CFBundleShortVersionString)" == "0.1.0" ]]
[[ "$(plist "$new" CFBundleShortVersionString)" == "0.1.1" ]]
[[ "$(plist "$old" CFBundleVersion)" == "1" ]]
[[ "$(plist "$new" CFBundleVersion)" == "2" ]]

# Seed the exact 0.1.0 storage format in only this disposable simulator.
# The separate functional test exercises the note editor's Save button.
xcrun simctl install "$sim" "$old"
xcrun simctl launch "$sim" "$bundle"
xcrun simctl terminate "$sim" "$bundle"
note="Library/Application Support/VoramniaMobile/scratchpad.txt"
old_data="$(xcrun simctl get_app_container "$sim" "$bundle" data)"
mkdir -p "$(dirname "$old_data/$note")"
printf 'Voramnia upgrade fixture: Andromeda\nKeep this exact note ✨\n' > "$temp/expected.txt"
cp "$temp/expected.txt" "$old_data/$note"

# Install the candidate directly over 0.1.0. No uninstall or data recreation.
xcrun simctl install "$sim" "$new"
installed="$(xcrun simctl get_app_container "$sim" "$bundle" app)"
[[ "$(plist "$installed" CFBundleShortVersionString)" == "0.1.1" ]]
new_data="$(xcrun simctl get_app_container "$sim" "$bundle" data)"
cmp "$temp/expected.txt" "$new_data/$note"
echo "A 0.1.0 note survived the in-place 0.1.1 simulator install byte-for-byte."

tests=( -project "$ios/VoramniaMobile.xcodeproj" -scheme VoramniaMobile -destination "$dest"
        -derivedDataPath "$temp/new-build" -parallel-testing-enabled NO CODE_SIGNING_ALLOWED=NO )
xcodebuild test-without-building "${tests[@]}" \
    -only-testing:VoramniaMobileUITests/MobileSmokeTests/testOpensUpgradedScratchpad \
    -resultBundlePath "$ios/MobileUpgrade.xcresult"
new_data="$(xcrun simctl get_app_container "$sim" "$bundle" data)"
cmp "$temp/expected.txt" "$new_data/$note"

xcodebuild test-without-building "${tests[@]}" \
    -only-testing:VoramniaMobileUITests/MobileSmokeTests/testNotesSurviveRelaunchAndSettingsAreBuiltIn \
    -resultBundlePath "$ios/MobilePreview.xcresult"
