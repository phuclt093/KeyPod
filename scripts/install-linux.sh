#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIB_DIR="$HOME/.local/lib/keypod"
APP_DIR="$HOME/.local/share/keypod"
BIN_DIR="$HOME/.local/bin"
IBUS_COMP_DIR="$HOME/.local/share/ibus/component"
AUTOSTART_DIR="$HOME/.config/autostart"

echo "==> 1. Biên dịch lõi KeyPod (C++17)..."
make -C "$ROOT_DIR" all

echo "==> 2. Cài thư viện & chương trình vào $APP_DIR (không cần sudo)..."
mkdir -p "$LIB_DIR" "$APP_DIR/icons" "$BIN_DIR" "$IBUS_COMP_DIR" "$AUTOSTART_DIR"
cp "$ROOT_DIR/build/libkeypod_core.so" "$LIB_DIR/libkeypod_core.so"
if [ -f "$ROOT_DIR/build/keypod-x11" ]; then
  cp "$ROOT_DIR/build/keypod-x11" "$LIB_DIR/keypod-x11"
  chmod +x "$LIB_DIR/keypod-x11"
fi
cp "$ROOT_DIR/platform/linux/keypod_core_ffi.py" "$APP_DIR/"
cp "$ROOT_DIR/platform/linux/keypod_ibus.py" "$APP_DIR/"
cp "$ROOT_DIR/platform/linux/keypod_tray.py" "$APP_DIR/"
cp "$ROOT_DIR/platform/linux/keypod_updater.py" "$APP_DIR/"
cp "$ROOT_DIR/platform/linux/autostart.py" "$APP_DIR/"
cp "$ROOT_DIR/VERSION" "$APP_DIR/VERSION"
cp "$ROOT_DIR/platform/linux/icons/"*.svg "$APP_DIR/icons/"
chmod +x "$APP_DIR/keypod_ibus.py" "$APP_DIR/keypod_tray.py"

cat > "$BIN_DIR/keypod" <<EOF
#!/usr/bin/env bash
exec /usr/bin/env python3 "$APP_DIR/keypod_tray.py" "\$@"
EOF
chmod +x "$BIN_DIR/keypod"

echo "==> 3. Đăng ký bộ gõ KeyPod với IBus (hỗ trợ cả X11 & Wayland)..."
cat > "$IBUS_COMP_DIR/keypod.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<component>
  <name>org.freedesktop.IBus.KeyPod</name>
  <description>Bộ gõ tiếng Việt KeyPod (MIT)</description>
  <exec>/usr/bin/env python3 $APP_DIR/keypod_ibus.py --ibus</exec>
  <version>1.0.0</version>
  <author>KeyPod Contributors</author>
  <license>MIT</license>
  <homepage>https://github.com/phuclt093/KeyPod</homepage>
  <textdomain>keypod</textdomain>
  <engines>
    <engine>
      <name>keypod</name>
      <language>vi</language>
      <license>MIT</license>
      <author>KeyPod Contributors</author>
      <layout>us</layout>
      <longname>KeyPod (Tiếng Việt)</longname>
      <description>Bộ gõ tiếng Việt Telex / VNI mã nguồn mở</description>
      <rank>99</rank>
      <symbol>V</symbol>
      <icon>$APP_DIR/icons/keypod-vi.svg</icon>
      <setup>/usr/bin/env python3 $APP_DIR/keypod_tray.py</setup>
    </engine>
  </engines>
</component>
EOF

echo "==> 4. Bật tự khởi động cùng máy ($AUTOSTART_DIR/keypod.desktop)..."
/usr/bin/env python3 -c "
import sys
sys.path.insert(0, '$APP_DIR')
import autostart
autostart.set_autostart(True, '/usr/bin/env python3 \"$APP_DIR/keypod_tray.py\"')
"

echo ""
echo "Cài đặt KeyPod hoàn tất!"
echo "Hướng dẫn kích hoạt lần đầu:"
echo "  1. Khởi động lại IBus: ibus restart"
echo "  2. Mở Cài đặt Bàn phím (Keyboard / IBus Preferences) → Thêm nguồn gõ 'Vietnamese → KeyPod (Tiếng Việt)'."
echo "  3. Mở biểu tượng khay hệ thống KeyPod: $BIN_DIR/keypod &"
echo "     (Từ lần đăng nhập sau KeyPod sẽ tự khởi động cùng máy!)"
