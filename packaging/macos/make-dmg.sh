#!/usr/bin/env bash
# Đóng gói KeyPod thành bộ cài nhấp đúp KeyPod-<version>-macOS.dmg (kéo-thả vào Applications)
# Hỗ trợ Universal Binary (Apple Silicon arm64 + Intel x86_64) trên macOS.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEFAULT_VER="$(tr -d '[:space:]' < "$ROOT_DIR/VERSION" 2>/dev/null || echo 1.0.10)"
VERSION="${KEYPOD_VERSION:-$DEFAULT_VER}"
OUT_DIR="$ROOT_DIR/dist"
STAGE="$ROOT_DIR/build-macos/dmg-stage"
APP_DIR="$ROOT_DIR/build-macos/KeyPod.app"
BIN_DIR="$APP_DIR/Contents/MacOS"
RES_DIR="$APP_DIR/Contents/Resources"

mkdir -p "$BIN_DIR" "$RES_DIR" "$OUT_DIR"
cp "$ROOT_DIR/platform/macos/Info.plist" "$APP_DIR/Contents/Info.plist"

# Cập nhật phiên bản trong Info.plist
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $VERSION" "$APP_DIR/Contents/Info.plist" 2>/dev/null || true

echo "==> 1. Biên dịch KeyPod.app (Universal arm64 + x86_64)..."
build_arch() {
  local arch="$1"
  local out="$2"
  clang++ -std=c++17 -O2 -fobjc-arc -arch "$arch" \
    -I"$ROOT_DIR/core/include" \
    "$ROOT_DIR/core/src/engine.cpp" \
    "$ROOT_DIR/core/src/config.cpp" \
    "$ROOT_DIR/core/src/c_api.cpp" \
    "$ROOT_DIR/platform/macos/main.mm" \
    -framework Cocoa \
    -framework ApplicationServices \
    -framework Carbon \
    -o "$out"
}

if build_arch arm64 "$ROOT_DIR/build-macos/KeyPod-arm64" && build_arch x86_64 "$ROOT_DIR/build-macos/KeyPod-x86_64"; then
  lipo -create -output "$BIN_DIR/KeyPod" "$ROOT_DIR/build-macos/KeyPod-arm64" "$ROOT_DIR/build-macos/KeyPod-x86_64"
  echo "    [OK] Đã tạo Universal Binary (Apple Silicon + Intel)."
else
  # Fallback biên dịch kiến trúc máy hiện tại
  clang++ -std=c++17 -O2 -fobjc-arc \
    -I"$ROOT_DIR/core/include" \
    "$ROOT_DIR/core/src/engine.cpp" \
    "$ROOT_DIR/core/src/config.cpp" \
    "$ROOT_DIR/core/src/c_api.cpp" \
    "$ROOT_DIR/platform/macos/main.mm" \
    -framework Cocoa \
    -framework ApplicationServices \
    -framework Carbon \
    -o "$BIN_DIR/KeyPod"
fi

echo "==> 2. Tạo biểu tượng ứng dụng KeyPod.icns..."
ICONSET="$ROOT_DIR/build-macos/KeyPod.iconset"
rm -rf "$ICONSET"
mkdir -p "$ICONSET"
# Vẽ PNG 1024x1024 trực tiếp bằng CoreGraphics (Swift có sẵn trên macOS) — không cần tool ngoài
if command -v swift >/dev/null 2>&1; then
  swift - "$ICONSET/icon_512x512@2x.png" <<'SWIFT'
import Cocoa
let outPath = CommandLine.arguments[1]
let size = CGSize(width: 1024, height: 1024)
let img = NSImage(size: size)
img.lockFocus()
let rect = NSRect(x: 64, y: 64, width: 896, height: 896)
let path = NSBezierPath(roundedRect: rect, xRadius: 210, yRadius: 210)
NSColor(calibratedRed: 0.86, green: 0.15, blue: 0.15, alpha: 1.0).setFill()
path.fill()
let attrs: [NSAttributedString.Key: Any] = [
  .font: NSFont.systemFont(ofSize: 600, weight: .heavy),
  .foregroundColor: NSColor.white
]
let str = NSAttributedString(string: "V", attributes: attrs)
let sz = str.size()
str.draw(at: NSPoint(x: (1024 - sz.width) / 2, y: (1024 - sz.height) / 2 - 15))
img.unlockFocus()
if let tiff = img.tiffRepresentation, let rep = NSBitmapImageRep(data: tiff), let png = rep.representation(using: .png, properties: [:]) {
  try png.write(to: URL(fileURLWithPath: outPath))
}
SWIFT
  for s in 16 32 128 256 512; do
    sips -z $s $s "$ICONSET/icon_512x512@2x.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    s2=$((s * 2))
    sips -z $s2 $s2 "$ICONSET/icon_512x512@2x.png" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o "$RES_DIR/KeyPod.icns"
  /usr/libexec/PlistBuddy -c "Add :CFBundleIconFile string KeyPod" "$APP_DIR/Contents/Info.plist" 2>/dev/null || \
    /usr/libexec/PlistBuddy -c "Set :CFBundleIconFile KeyPod" "$APP_DIR/Contents/Info.plist"
fi

# Ký ad-hoc để macOS cho chạy mượt
codesign --force --deep --sign - "$APP_DIR" 2>/dev/null || true

echo "==> 3. Tạo bộ cài nhấp đúp kéo-thả .dmg..."
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp -R "$APP_DIR" "$STAGE/KeyPod.app"
ln -s /Applications "$STAGE/Applications"
cp "$ROOT_DIR/README.md" "$STAGE/Hướng dẫn sử dụng.md"

DMG_PATH="$OUT_DIR/KeyPod-${VERSION}-macOS.dmg"
rm -f "$DMG_PATH"
hdiutil create -volname "KeyPod ${VERSION}" -srcfolder "$STAGE" -ov -format UDZO "$DMG_PATH"
ls -lh "$DMG_PATH"
echo "Hoàn tất bộ cài nhấp đúp macOS: $DMG_PATH"
