#!/usr/bin/env bash
set -euo pipefail

rm -rf "$HOME/.local/lib/keypod"
rm -rf "$HOME/.local/share/keypod"
rm -f "$HOME/.local/bin/keypod"
rm -f "$HOME/.local/share/ibus/component/keypod.xml"
rm -f "$HOME/.config/autostart/keypod.desktop"

echo "Đã gỡ cài đặt KeyPod khỏi thư mục người dùng."
echo "(File cấu hình ~/.config/keypod/config.ini được giữ lại — bạn có thể tự xóa nếu muốn.)"
