#!/usr/bin/env bash
#
# Create the drag-to-install disk image with stock macOS tools.
#

set -euo pipefail
app="${1:-zig-out/sniplite.app}"
out="$(dirname "$app")/sniplite-macOS-arm64.dmg"
stage=$(mktemp -d)
volume="$stage/sniplite"
mounted=false
cleanup() {
    if $mounted; then
        hdiutil detach "$volume" -quiet -force || return
    fi
    rm -rf "$stage"
}
trap cleanup EXIT

xcrun clang -fobjc-arc -framework Cocoa scripts/macos/dmg_background.m -o "$stage/background"
hdiutil create -quiet -size 8m -fs HFS+ -volname sniplite "$stage/install.dmg"
hdiutil attach -quiet -noautoopen -mountpoint "$volume" "$stage/install.dmg"
mounted=true
# Cloud folders can attach Finder metadata after the app is signed.
ditto --norsrc --noextattr "$app" "$volume/sniplite.app"
codesign --verify --strict "$volume/sniplite.app"
ln -s /Applications "$volume/Applications"
mkdir "$volume/.background"
"$stage/background" "$volume/.background/install.tiff"

# Refuse to change a different sniplite disk if one is already open.
osascript - "$volume" <<'APPLESCRIPT'
on run argv
    set root to item 1 of argv
    set expectedVolume to (POSIX file root) as alias
    tell application "Finder"
        if (disk "sniplite" as alias) is not expectedVolume then error "Eject the other sniplite volume first."
        tell disk "sniplite"
            open
            set win to container window
            set current view of win to icon view
            set toolbar visible of win to false
            set statusbar visible of win to false
            set bounds of win to {180, 120, 740, 448}
            set opts to icon view options of win
            set arrangement of opts to not arranged
            set icon size of opts to 100
            set text size of opts to 13
            set background picture of opts to file ".background:install.tiff"
            set position of item "sniplite.app" to {125, 130}
            set position of item "Applications" to {435, 130}
            update without registering applications
            delay 1
            close win
        end tell
    end tell
end run
APPLESCRIPT
for ((i=0; i<50; ++i)); do
    if [ -s "$volume/.DS_Store" ]; then break; fi
    sleep 0.1
done
test -s "$volume/.DS_Store"
hdiutil detach "$volume" -quiet
mounted=false
hdiutil convert -quiet "$stage/install.dmg" -format UDZO -imagekey zlib-level=9 -o "$stage/final.dmg"
hdiutil verify -quiet "$stage/final.dmg"
mv -f "$stage/final.dmg" "$out"
echo "Packaged $out"
