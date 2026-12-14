#!/usr/bin/env bash
#
# package.sh
#
# Packages the stripped macOS executable into a minimal sniplite.app bundle.
#

set -euo pipefail

BIN="${1:?missing executable}"
ICON="${2:?missing app icon}"
OUT="${3:?missing output directory}"
BUDGET="${4:?missing size target}"
# Cloud-backed directories can add Finder metadata while codesign is running.
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
APP="$stage/sniplite.app"
DEST="$OUT/sniplite.app"
VERSION=$(sed -n 's/^pub const version = "\([0-9.]*\)";.*/\1/p' src/core/config.zig)
test -n "$VERSION"

mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/sniplite"
strip -x "$APP/Contents/MacOS/sniplite"

cp "$ICON" "$APP/Contents/Resources/sniplite.icns"

cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>sniplite</string>
  <key>CFBundleDisplayName</key><string>sniplite</string>
  <!-- Preserve the existing macOS privacy and preferences identity. -->
  <key>CFBundleIdentifier</key><string>io.github.mrtangluyao.sniplite-next</string>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>CFBundleLocalizations</key>
  <array>
    <string>en</string><string>zh-Hans</string><string>zh-Hant</string><string>ja</string>
    <string>ko</string><string>fr</string><string>de</string><string>es</string>
  </array>
  <key>CFBundleIconFile</key><string>sniplite.icns</string>
  <key>CFBundleExecutable</key><string>sniplite</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>LSUIElement</key><true/>
  <key>LSEnvironment</key><dict><key>MallocLargeCache</key><string>0</string></dict>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSMicrophoneUsageDescription</key>
  <string>Include your voice in screen recordings when you select the microphone.</string>
</dict>
</plist>
PLIST

while IFS='|' read -r language purpose; do
    folder="$APP/Contents/Resources/$language.lproj"
    mkdir -p "$folder"
    printf '"NSMicrophoneUsageDescription" = "%s";\n' "$purpose" > "$folder/InfoPlist.strings"
done <<'LANGUAGES'
zh-Hans|选择麦克风作为音源时，录屏会同时录制你的声音。
zh-Hant|選擇麥克風作為音源時，螢幕錄製會同時錄製你的聲音。
ja|マイクを選択すると、画面収録と一緒に音声を録音します。
ko|마이크를 선택하면 화면과 함께 목소리를 녹음합니다.
fr|Si vous choisissez le microphone, votre voix sera incluse dans l’enregistrement d’écran.
de|Wenn du das Mikrofon auswählst, wird deine Stimme bei der Bildschirmaufnahme mit aufgezeichnet.
es|Si seleccionas el micrófono, se incluirá tu voz en la grabación de pantalla.
LANGUAGES

cat > "$stage/audio.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict><key>com.apple.security.device.audio-input</key><true/></dict>
</plist>
PLIST

if [ -z "${SIGN_ID:-}" ]; then
    identities=$(security find-identity -v -p codesigning 2>/dev/null || true)
    for identity in "sniplite Local Signing" "sniplite-next Local Signing"; do
        if [[ "$identities" == *"\"$identity\""* ]]; then
            SIGN_ID="$identity"
            break
        fi
    done
fi

if [ "${SIGN_ID:--}" = - ]; then
    echo "Local ad hoc build. Privacy grants may expire on replacement." >&2
fi
codesign --force --options runtime --entitlements "$stage/audio.plist" --sign "${SIGN_ID:--}" "$APP"
codesign --verify --strict "$APP"
codesign -d --entitlements - --xml "$APP" 2>/dev/null | grep -Fq '<key>com.apple.security.device.audio-input</key>'
size=$(stat -f %z "$APP/Contents/MacOS/sniplite")
if (( size > BUDGET )); then
    echo "warning: signed executable exceeds the size target ($size > $BUDGET bytes)" >&2
fi
mkdir -p "$OUT"
rm -rf "$DEST"
mv "$APP" "$DEST"
echo "Packaged $DEST (signed with: ${SIGN_ID:-ad hoc})"
bash scripts/macos/package_dmg.sh "$DEST"
