#!/bin/bash
# Build only the optional OCR-2 resource. The signed main app stays independent.
set -euo pipefail
export LC_ALL=C TZ=UTC
cd "$(dirname "$0")/../../.."
test "$(uname -s) $(uname -m)" = 'Darwin arm64'
scripts=scripts/macos/ocr
out="$PWD/zig-out"
cache="$out/ocr-2"
mkdir -p "$cache"
work=$(mktemp -d "$out/.ocr.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
module="$work/ocr"
mkdir "$module"

fetch() {
    local path="$cache/$1"
    if [[ ! -f $path ]]; then
        curl --disable -fsSL --proto '=https' --retry 3 --max-time 180 -o "$work/input" "$2"
        echo "$3  $work/input" | shasum -a 256 -c -
        mv "$work/input" "$path"
    else
        echo "$3  $path" | shasum -a 256 -c -
    fi
}

ort=onnxruntime-osx-arm64-1.26.0
fetch "$ort.tgz" "https://github.com/microsoft/onnxruntime/releases/download/v1.26.0/$ort.tgz" \
    7a1280bbb1701ea514f71828765237e7896e0f2e1cd332f1f70dbd5c3e33aca3
fetch sniplite_ocr.zip 'https://github.com/MrTangLuyao/sniplite/releases/download/ocr-2/sniplite_ocr.zip' \
    95f755e54b201f0276e6e024300ff9185486774301cdfdeae57dc874caffb29e
tar -xzf "$cache/$ort.tgz" -C "$work"
runtime="$work/$ort"
cp "$runtime/lib/libonnxruntime.1.26.0.dylib" "$module/libonnxruntime.1.dylib"
cp "$runtime/LICENSE" "$module/LICENSE-onnxruntime.txt"
cp "$runtime/ThirdPartyNotices.txt" "$module/ThirdPartyNotices-onnxruntime.txt"
cp LICENSE "$module/LICENSE-sniplite.txt"
cp "$scripts/NOTICE.txt" "$module/NOTICE.txt"
unzip -qj "$cache/sniplite_ocr.zip" ocr/PP-OCRv6_det_tiny.onnx ocr/PP-OCRv6_rec_tiny.onnx \
    ocr/LICENSE-PaddleOCR.txt -d "$module"

xcrun clang -arch arm64 -mmacosx-version-min=14.0 -std=c11 -O3 -ffp-contract=off -Wall -Wextra \
    -isystem "$runtime/include" "$scripts/recognize.c" -L"$module" -lonnxruntime.1 \
    -Wl,-rpath,@executable_path -Wl,-dead_strip -Wl,-x -o "$module/sniplite-ocr"
chmod 644 "$module/"*.txt "$module/"*.onnx
chmod 755 "$module/sniplite-ocr" "$module/libonnxruntime.1.dylib"
for name in libonnxruntime.1.dylib sniplite-ocr; do
    codesign --force --sign - --timestamp=none "$module/$name"
    codesign --verify --strict "$module/$name"
done

artifact=sniplite_ocr_macos_arm64.zip
(
    cd "$work"
    touch -t 200001010000 ocr/*
    zip -q -X -9 "$artifact" ocr/*
    unzip -tq "$artifact"
)

mv "$work/$artifact" "$out/$artifact"
(cd "$out" && shasum -a 256 "$artifact" | tee "$artifact.sha256")
