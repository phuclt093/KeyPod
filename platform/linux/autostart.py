#!/usr/bin/env python3
"""Quản lý tự khởi động (XDG Autostart) cho KeyPod trên Linux (hỗ trợ cả bản cài user & gói .deb)."""
import os
from pathlib import Path

SYSTEM_AUTOSTART = Path("/etc/xdg/autostart/keypod.desktop")


def autostart_file() -> Path:
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(xdg) if xdg else Path.home() / ".config"
    return base / "autostart" / "keypod.desktop"


def is_autostart_enabled() -> bool:
    user_file = autostart_file()
    if user_file.exists():
        text = user_file.read_text(encoding="utf-8", errors="replace")
        for line in text.splitlines():
            t = line.strip()
            if t.startswith("Hidden="):
                return t.split("=", 1)[1].strip().lower() != "true"
            if t.startswith("X-GNOME-Autostart-enabled="):
                if t.split("=", 1)[1].strip().lower() == "false":
                    return False
        return True
    return SYSTEM_AUTOSTART.exists()


def set_autostart(enabled: bool, exec_cmd: str = "") -> bool:
    path = autostart_file()
    if not enabled:
        try:
            if SYSTEM_AUTOSTART.exists():
                # Ghi đè chuẩn XDG để tắt autostart toàn hệ thống cho user hiện tại
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(
                    "[Desktop Entry]\n"
                    "Type=Application\n"
                    "Name=KeyPod\n"
                    "Hidden=true\n"
                    "X-GNOME-Autostart-enabled=false\n",
                    encoding="utf-8",
                )
            elif path.exists():
                path.unlink()
            return True
        except OSError:
            return False

    if not exec_cmd:
        if Path("/usr/bin/keypod").exists():
            exec_cmd = "/usr/bin/keypod --background"
        else:
            tray = Path(__file__).resolve().parent / "keypod_tray.py"
            exec_cmd = f'/usr/bin/env python3 "{tray}" --background'

    icon_name = "keypod" if Path("/usr/share/icons/hicolor/scalable/apps/keypod.svg").exists() else str(
        Path(__file__).resolve().parent / "icons" / "keypod-vi.svg"
    )
    content = (
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Version=1.0\n"
        "Name=KeyPod\n"
        "GenericName=Bộ gõ tiếng Việt KeyPod\n"
        "Comment=Bộ gõ tiếng Việt mã nguồn mở đa nền tảng (Telex/VNI)\n"
        f"Exec={exec_cmd}\n"
        f"Icon={icon_name}\n"
        "Terminal=false\n"
        "Categories=Utility;\n"
        "StartupNotify=false\n"
        "Hidden=false\n"
        "X-GNOME-Autostart-enabled=true\n"
    )
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")
        return True
    except OSError:
        return False
