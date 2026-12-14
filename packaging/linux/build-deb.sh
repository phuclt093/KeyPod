#!/usr/bin/env bash
# Đóng gói file .deb nhấp đúp cài đặt cho Ubuntu / Linux Mint / Debian / Pop!_OS / Zorin OS
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEFAULT_VER="$(tr -d '[:space:]' < "$ROOT_DIR/VERSION" 2>/dev/null || echo 1.0.10)"
VERSION="${KEYPOD_VERSION:-$DEFAULT_VER}"
ARCH="$(dpkg --print-architecture 2>/dev/null || echo amd64)"
PKG_NAME="keypod_${VERSION}_${ARCH}"
STAGE="$ROOT_DIR/build/deb-stage/$PKG_NAME"
OUT_DIR="$ROOT_DIR/dist"
OUT_DEB="$OUT_DIR/${PKG_NAME}.deb"

echo "==> 1. Biên dịch lõi KeyPod (libkeypod_core.so)..."
make -C "$ROOT_DIR" all

echo "==> 2. Chuẩn bị cây thư mục gói Debian ($PKG_NAME)..."
rm -rf "$STAGE"
mkdir -p \
  "$STAGE/DEBIAN" \
  "$STAGE/usr/lib/keypod" \
  "$STAGE/usr/share/keypod/icons" \
  "$STAGE/usr/bin" \
  "$STAGE/usr/share/ibus/component" \
  "$STAGE/usr/share/applications" \
  "$STAGE/etc/xdg/autostart" \
  "$STAGE/usr/share/icons/hicolor/scalable/apps" \
  "$STAGE/usr/share/doc/keypod" \
  "$OUT_DIR"

cp "$ROOT_DIR/build/libkeypod_core.so" "$STAGE/usr/lib/keypod/libkeypod_core.so"
if [ -f "$ROOT_DIR/build/keypod-x11" ]; then
  cp "$ROOT_DIR/build/keypod-x11" "$STAGE/usr/lib/keypod/keypod-x11"
  chmod 755 "$STAGE/usr/lib/keypod/keypod-x11"
fi
cp "$ROOT_DIR/platform/linux/keypod_core_ffi.py" "$STAGE/usr/share/keypod/"
cp "$ROOT_DIR/platform/linux/keypod_ibus.py" "$STAGE/usr/share/keypod/"
cp "$ROOT_DIR/platform/linux/keypod_tray.py" "$STAGE/usr/share/keypod/"
cp "$ROOT_DIR/platform/linux/keypod_updater.py" "$STAGE/usr/share/keypod/"
cp "$ROOT_DIR/platform/linux/autostart.py" "$STAGE/usr/share/keypod/"
printf '%s\n' "${VERSION}" > "$STAGE/usr/share/keypod/VERSION"
cp "$ROOT_DIR/platform/linux/icons/"*.svg "$STAGE/usr/share/keypod/icons/"
cp "$ROOT_DIR/platform/linux/icons/keypod-vi.svg" "$STAGE/usr/share/icons/hicolor/scalable/apps/keypod.svg"
cp "$ROOT_DIR/LICENSE" "$STAGE/usr/share/doc/keypod/copyright"
cp "$ROOT_DIR/README.md" "$STAGE/usr/share/doc/keypod/README.md"
chmod 755 "$STAGE/usr/share/keypod/keypod_ibus.py" "$STAGE/usr/share/keypod/keypod_tray.py"

cat > "$STAGE/usr/bin/keypod" <<'EOF'
#!/usr/bin/env bash
exec /usr/bin/env python3 /usr/share/keypod/keypod_tray.py "$@"
EOF
chmod 755 "$STAGE/usr/bin/keypod"

cat > "$STAGE/usr/share/ibus/component/keypod.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<component>
  <name>org.freedesktop.IBus.KeyPod</name>
  <description>Bộ gõ tiếng Việt KeyPod (MIT)</description>
  <exec>/usr/bin/env python3 /usr/share/keypod/keypod_ibus.py --ibus</exec>
  <version>${VERSION}</version>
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
      <icon>/usr/share/icons/hicolor/scalable/apps/keypod.svg</icon>
      <setup>/usr/bin/keypod --settings</setup>
    </engine>
  </engines>
</component>
EOF

cat > "$STAGE/usr/share/applications/keypod.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Version=1.0
Name=KeyPod
GenericName=Bộ gõ tiếng Việt
Comment=Bộ gõ tiếng Việt mã nguồn mở đa nền tảng (Telex / VNI)
Exec=/usr/bin/keypod --background --settings
Icon=keypod
Terminal=false
Categories=Utility;
Keywords=vietnamese;ime;telex;vni;keyboard;tieng viet;
StartupNotify=false
EOF

cat > "$STAGE/etc/xdg/autostart/keypod.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Version=1.0
Name=KeyPod
GenericName=Bộ gõ tiếng Việt
Comment=Tự khởi động khay hệ thống KeyPod khi đăng nhập
Exec=/usr/bin/keypod --background
Icon=keypod
Terminal=false
Categories=Utility;
StartupNotify=false
X-GNOME-Autostart-enabled=true
EOF

if command -v desktop-file-validate >/dev/null 2>&1; then
  desktop-file-validate "$STAGE/usr/share/applications/keypod.desktop"
  desktop-file-validate "$STAGE/etc/xdg/autostart/keypod.desktop"
fi

INSTALLED_KB="$(du -sk "$STAGE/usr" "$STAGE/etc" | awk '{s+=$1} END {print s}')"

cat > "$STAGE/DEBIAN/control" <<EOF
Package: keypod
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_KB}
Maintainer: KeyPod Contributors <keypod@localhost>
Depends: libc6, libstdc++6, libx11-6, libxtst6, python3, python3-gi, gir1.2-gtk-3.0, gir1.2-ibus-1.0, ibus
Recommends: gir1.2-ayatanaappindicator3-0.1
Description: Bộ gõ tiếng Việt mã nguồn mở (Telex / VNI)
 KeyPod là bộ gõ tiếng Việt gọn nhẹ, hoạt động hoàn toàn ngoại tuyến,
 giấy phép MIT miễn phí cho cá nhân, doanh nghiệp và cơ quan.
 Hỗ trợ Telex, VNI, Unicode, TCVN3, VNI-Windows, tự khôi phục tiếng Anh,
 bảng gõ tắt và tự khởi động cùng hệ thống (hỗ trợ cả X11 và Wayland qua IBus).
EOF

cat > "$STAGE/DEBIAN/postinst" <<'EOF'
#!/usr/bin/env bash
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
# Làm mới bộ nhớ đệm IBus để KeyPod hiện ngay trong danh sách bộ gõ
if command -v ibus >/dev/null 2>&1; then
  ibus write-cache --system >/dev/null 2>&1 || true
fi
# Khởi động lại bản KeyPod mới nhất trên màn hình người dùng sau khi cài/nâng cấp .deb
pkill -f '/usr/share/keypod/keypod_tray.py' >/dev/null 2>&1 || true
pkill -f '/usr/lib/keypod/keypod-x11' >/dev/null 2>&1 || true
sleep 0.3
TARGET_USER="${SUDO_USER:-${PKEXEC_UID:+$(id -nu "$PKEXEC_UID" 2>/dev/null || true)}}"
if [ -z "$TARGET_USER" ] || [ "$TARGET_USER" = "root" ]; then
  TARGET_USER="$(who 2>/dev/null | awk '$2 ~ /^(:|tty)/ {print $1; exit}')"
fi
if [ -n "$TARGET_USER" ] && [ "$TARGET_USER" != "root" ]; then
  TARGET_UID="$(id -u "$TARGET_USER" 2>/dev/null || true)"
  if [ -n "$TARGET_UID" ]; then
    TARGET_DISPLAY="$(who 2>/dev/null | awk -v u="$TARGET_USER" '$1==u && $2 ~ /^:[0-9]+/ {print $2; exit}')"
    if [ -z "$TARGET_DISPLAY" ]; then
      TARGET_DISPLAY="$(ls /tmp/.X11-unix/ 2>/dev/null | sed 's/^X/:/' | head -n 1 || true)"
    fi
    TARGET_DISPLAY="${TARGET_DISPLAY:-:0}"
    if command -v systemd-run >/dev/null 2>&1 && [ -S "/run/user/$TARGET_UID/bus" ]; then
      systemd-run --machine="${TARGET_USER}@.host" --user --no-block \
        --setenv="DISPLAY=$TARGET_DISPLAY" \
        --setenv="XDG_RUNTIME_DIR=/run/user/$TARGET_UID" \
        --setenv="DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$TARGET_UID/bus" \
        /usr/bin/keypod --background >/dev/null 2>&1 || \
      su - "$TARGET_USER" -c "DISPLAY=$TARGET_DISPLAY XDG_RUNTIME_DIR=/run/user/$TARGET_UID DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$TARGET_UID/bus nohup /usr/bin/keypod --background >/dev/null 2>&1 &" >/dev/null 2>&1 || true
    else
      su - "$TARGET_USER" -c "DISPLAY=$TARGET_DISPLAY XDG_RUNTIME_DIR=/run/user/$TARGET_UID DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$TARGET_UID/bus nohup /usr/bin/keypod --background >/dev/null 2>&1 &" >/dev/null 2>&1 || true
    fi
  fi
fi
exit 0
EOF
chmod 755 "$STAGE/DEBIAN/postinst"

cat > "$STAGE/DEBIAN/postrm" <<'EOF'
#!/usr/bin/env bash
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
if command -v ibus >/dev/null 2>&1; then
  ibus write-cache --system >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 755 "$STAGE/DEBIAN/postrm"

echo "==> 3. Đóng gói $OUT_DEB..."
dpkg-deb --root-owner-group --build "$STAGE" "$OUT_DEB"
ls -lh "$OUT_DEB"
echo "Hoàn tất gói cài đặt nhấp đúp Linux: $OUT_DEB"
