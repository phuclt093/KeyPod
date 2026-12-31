#!/usr/bin/env python3
"""
KeyPod IBus Engine cho Linux (chạy ổn định trên cả X11 lẫn Wayland).
Sử dụng preedit mượt mà của IBus và lõi C++ libkeypod_core.so.
"""
import argparse
import os
import sys
from pathlib import Path

import gi
gi.require_version("IBus", "1.0")
from gi.repository import GLib, IBus

sys.path.insert(0, str(Path(__file__).resolve().parent))
from keypod_core_ffi import CoreEngine


class KeyPodIBusEngine(IBus.Engine):
    def __init__(self):
        super().__init__()
        self._engine = CoreEngine()
        self._preedit_visible = False

    def _update_preedit(self, text: str) -> None:
        if not text:
            if self._preedit_visible:
                self.hide_preedit_text()
                self._preedit_visible = False
            return
        attrs = IBus.AttrList()
        attrs.append(IBus.attr_underline_new(IBus.AttrUnderline.SINGLE, 0, len(text)))
        it = IBus.Text.new_from_string(text)
        it.set_attributes(attrs)
        self.update_preedit_text(it, len(text), True)
        self._preedit_visible = True

    def _commit(self, text: str) -> None:
        if self._preedit_visible:
            self.hide_preedit_text()
            self._preedit_visible = False
        if text:
            self.commit_text(IBus.Text.new_from_string(text))

    def _flush_current_word(self, delimiter: str = "") -> None:
        cur = self._engine.current_word()
        handled, bs, text = self._engine.process_word_break(delimiter)
        if handled:
            # Tính kết quả sau khi áp dụng bs + text lên từ đang preedit
            if bs >= len(cur):
                final = text
            elif bs > 0:
                final = cur[:-bs] + text
            else:
                final = cur + text
            self._commit(final)
        else:
            if cur or delimiter:
                self._commit(cur + delimiter)

    def do_process_key_event(self, keyval: int, keycode: int, state: int) -> bool:
        # Bỏ qua sự kiện nhả phím
        if state & IBus.ModifierType.RELEASE_MASK:
            return False

        self._engine.reload_if_changed()
        cfg = self._engine.get_config()

        # Phím tắt Ctrl+Shift+Space hoặc Alt+Z để đổi nhanh chế độ V/E
        ctrl = bool(state & IBus.ModifierType.CONTROL_MASK)
        alt = bool(state & IBus.ModifierType.MOD1_MASK)
        shift = bool(state & IBus.ModifierType.SHIFT_MASK)
        super_key = bool(state & IBus.ModifierType.SUPER_MASK)

        if alt and not ctrl and not super_key and keyval in (IBus.KEY_z, IBus.KEY_Z):
            self._flush_current_word()
            cfg.enabled = 0 if cfg.enabled else 1
            self._engine.set_config(cfg)
            self._engine.save_config()
            return True

        # Không can thiệp phím tắt có Ctrl / Alt / Super
        if ctrl or alt or super_key:
            if self._engine.current_word():
                self._flush_current_word()
            return False

        if not cfg.enabled:
            return False

        # Phím Backspace trong từ đang gõ
        if keyval == IBus.KEY_BackSpace:
            if not self._engine.current_word():
                return False
            self._engine.process_backspace()
            self._update_preedit(self._engine.current_word())
            return True

        # Phím Esc: khôi phục từ thô chưa bỏ dấu
        if keyval == IBus.KEY_Escape:
            if not self._engine.current_word():
                return False
            handled, _, _ = self._engine.restore_raw()
            if handled:
                self._update_preedit(self._engine.current_word())
                return True
            self._flush_current_word()
            return False

        # Phím kết thúc từ không in được (Enter, Tab, mũi tên, Home, End...)
        if keyval in (
            IBus.KEY_Return, IBus.KEY_KP_Enter, IBus.KEY_Tab, IBus.KEY_ISO_Left_Tab,
            IBus.KEY_Left, IBus.KEY_Right, IBus.KEY_Up, IBus.KEY_Down,
            IBus.KEY_Home, IBus.KEY_End, IBus.KEY_Page_Up, IBus.KEY_Page_Down,
        ):
            if self._engine.current_word():
                self._flush_current_word()
            return False

        # IBus đã phân biệt số với phím điều hướng theo NumLock.
        if IBus.KEY_KP_0 <= keyval <= IBus.KEY_KP_9:
            keyval = ord("0") + keyval - IBus.KEY_KP_0

        # Ký tự ASCII in được (0x20..0x7E)
        if 0x20 <= keyval <= 0x7E:
            ch = chr(keyval)
            is_word_char = ch.isalpha() or (cfg.method == 1 and ch.isdigit())
            if not is_word_char:
                if self._engine.current_word():
                    self._flush_current_word(ch)
                    return True
                return False

            self._engine.process_char(ch)
            self._update_preedit(self._engine.current_word())
            return True

        return False

    def do_focus_out(self) -> None:
        if self._engine.current_word():
            self._flush_current_word()
        super().do_focus_out()

    def do_reset(self) -> None:
        self._engine.reset()
        self._update_preedit("")
        super().do_reset()


class KeyPodIBusApp:
    def __init__(self, exec_by_ibus: bool):
        IBus.init()
        self._bus = IBus.Bus()
        self._bus.connect("disconnected", self._on_disconnected)
        self._factory = IBus.Factory.new(self._bus.get_connection())
        self._factory.add_engine("keypod", KeyPodIBusEngine)
        if exec_by_ibus:
            self._bus.request_name("org.freedesktop.IBus.KeyPod", 0)
        else:
            comp = IBus.Component.new(
                "org.freedesktop.IBus.KeyPod",
                "Bộ gõ tiếng Việt KeyPod (MIT)",
                "1.0.0",
                "MIT",
                "KeyPod Contributors",
                "https://github.com/phuclt093/KeyPod",
                "",
                "keypod",
            )
            icon = str(Path(__file__).resolve().parent / "icons" / "keypod-vi.svg")
            desc = IBus.EngineDesc.new(
                "keypod",
                "KeyPod (Tiếng Việt)",
                "Bộ gõ tiếng Việt Telex / VNI mã nguồn mở",
                "vi",
                "MIT",
                "KeyPod Contributors",
                icon,
                "us",
            )
            comp.add_engine(desc)
            self._bus.register_component(comp)
        self._loop = GLib.MainLoop()

    def run(self) -> None:
        self._loop.run()

    def _on_disconnected(self, _bus) -> None:
        self._loop.quit()


def main() -> None:
    parser = argparse.ArgumentParser(description="KeyPod IBus Engine")
    parser.add_argument("--ibus", action="store_true", help="Khởi chạy bởi ibus-daemon")
    args = parser.parse_args()
    app = KeyPodIBusApp(exec_by_ibus=args.ibus)
    app.run()


if __name__ == "__main__":
    main()
