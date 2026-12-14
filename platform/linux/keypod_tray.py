#!/usr/bin/env python3
"""
KeyPod System Tray & Cài đặt GTK3 cho Linux.
- Tự động chạy chế độ gõ trực tiếp X11 (keypod-x11) trên X11 — gõ tiếng Việt ngay lập tức không cần IBus/Fcitx!
- Hỗ trợ thêm IBus Engine cho Wayland.
- Single-instance: mở lại KeyPod từ Start Menu sẽ bật ngay cửa sổ Cài đặt lên trên cùng.
- Biểu tượng V (đỏ) / E (xanh) trên khay hệ thống (AyatanaAppIndicator3 / Gtk.StatusIcon).
"""
import atexit
import os
import signal
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Dict, Optional

import gi
gi.require_version("Gdk", "3.0")
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, Gtk

try:
    gi.require_version("AyatanaAppIndicator3", "0.1")
    from gi.repository import AyatanaAppIndicator3 as AppIndicator
except Exception:
    AppIndicator = None

sys.path.insert(0, str(Path(__file__).resolve().parent))
import autostart
import keypod_updater
from keypod_core_ffi import CoreEngine, default_config_path, read_macros_from_ini

ICONS_DIR = Path(__file__).resolve().parent / "icons"


def socket_path() -> Path:
    base = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache"))) / "keypod"
    base.mkdir(parents=True, exist_ok=True)
    return base / "tray.sock"


def notify_existing_instance(cmd: str = "show") -> bool:
    sp = socket_path()
    if not sp.exists():
        return False
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(0.6)
            s.connect(str(sp))
            s.sendall(cmd.encode("utf-8"))
        return True
    except OSError:
        try:
            sp.unlink()
        except OSError:
            pass
        return False


def find_x11_daemon() -> Optional[Path]:
    here = Path(__file__).resolve().parent
    candidates = [
        here.parent.parent / "build" / "keypod-x11",
        Path("/usr/lib/keypod/keypod-x11"),
        Path.home() / ".local" / "lib" / "keypod" / "keypod-x11",
        Path("/usr/local/lib/keypod/keypod-x11"),
    ]
    for p in candidates:
        if p.is_file() and os.access(p, os.X_OK):
            return p
    return None


def is_x11_session() -> bool:
    st = os.environ.get("XDG_SESSION_TYPE", "").lower()
    if st == "wayland":
        return False
    return bool(os.environ.get("DISPLAY"))


class SettingsWindow(Gtk.Window):
    def __init__(self, core: CoreEngine, on_change, x11_active: bool, on_check_update=None):
        super().__init__(title=f"KeyPod v{keypod_updater.get_current_version()} — Bộ gõ tiếng Việt (MIT)")
        self._core = core
        self._on_change = on_change
        self._on_check_update = on_check_update
        self._x11_active = x11_active
        self._loading = False
        self.set_default_size(500, 560)
        self.set_border_width(14)
        self.set_position(Gtk.WindowPosition.CENTER)
        icon_file = ICONS_DIR / "keypod-vi.svg"
        if icon_file.is_file():
            try:
                self.set_icon_from_file(str(icon_file))
            except Exception:
                pass

        vbox = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
        self.add(vbox)

        # ---- Thanh trạng thái trực quan ----
        status_frame = Gtk.Frame()
        status_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
        status_box.set_border_width(10)
        status_frame.add(status_box)
        self._lbl_status = Gtk.Label(xalign=0)
        self._lbl_status.set_line_wrap(True)
        status_box.pack_start(self._lbl_status, False, False, 0)

        test_row = Gtk.Box(spacing=6)
        test_row.pack_start(Gtk.Label(label="Gõ thử ngay:"), False, False, 0)
        self._test_entry = Gtk.Entry()
        self._test_entry.set_placeholder_text("Thử gõ: Tieengs Vieetj (Ctrl+Shift hoặc Alt+Z để đổi V/E)")
        test_row.pack_start(self._test_entry, True, True, 0)
        status_box.pack_start(test_row, False, False, 0)
        vbox.pack_start(status_frame, False, False, 0)

        notebook = Gtk.Notebook()
        vbox.pack_start(notebook, True, True, 0)

        # ---- Tab 1: Cài đặt chung ----
        general = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        general.set_border_width(12)
        notebook.append_page(general, Gtk.Label(label="Cơ bản"))

        grid = Gtk.Grid(column_spacing=12, row_spacing=8)
        general.pack_start(grid, False, False, 0)

        self._method = Gtk.ComboBoxText()
        self._method.append_text("Telex")
        self._method.append_text("VNI")
        self._method.connect("changed", self._on_instant_change)
        grid.attach(Gtk.Label(label="Kiểu gõ:", xalign=0), 0, 0, 1, 1)
        grid.attach(self._method, 1, 0, 1, 1)

        self._charset = Gtk.ComboBoxText()
        self._charset.append_text("Unicode (dựng sẵn — khuyên dùng)")
        self._charset.append_text("TCVN3 (ABC / .VnTime)")
        self._charset.append_text("VNI-Windows (VNI-Times)")
        self._charset.connect("changed", self._on_instant_change)
        grid.attach(Gtk.Label(label="Bảng mã:", xalign=0), 0, 1, 1, 1)
        grid.attach(self._charset, 1, 1, 1, 1)

        self._chk_enabled = Gtk.CheckButton(label="Bật gõ tiếng Việt (Ctrl+Shift hoặc Alt+Z để đổi nhanh V/E)")
        self._chk_modern = Gtk.CheckButton(label="Đặt dấu kiểu mới (oà, uý thay vì òa, úy)")
        self._chk_spell = Gtk.CheckButton(label="Kiểm tra chính tả tiếng Việt")
        self._chk_restore = Gtk.CheckButton(label="Tự động khôi phục từ tiếng Anh (windows, software…)")
        self._chk_free = Gtk.CheckButton(label="Cho phép bỏ dấu tự do ở cuối từ")
        self._chk_w = Gtk.CheckButton(label="Gõ 'w' độc lập thành 'ư' (Telex)")
        self._chk_macro = Gtk.CheckButton(label="Bật bảng gõ tắt (Macro)")
        self._chk_autostart = Gtk.CheckButton(label="Tự khởi động KeyPod khi mở máy")

        for chk in (
            self._chk_enabled, self._chk_modern, self._chk_spell,
            self._chk_restore, self._chk_free, self._chk_w,
            self._chk_macro, self._chk_autostart,
        ):
            chk.connect("toggled", self._on_instant_change)
            general.pack_start(chk, False, False, 0)

        # ---- Tab 2: Bảng gõ tắt ----
        macro_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        macro_box.set_border_width(12)
        notebook.append_page(macro_box, Gtk.Label(label="Gõ tắt (Macro)"))

        self._store = Gtk.ListStore(str, str)
        tree = Gtk.TreeView(model=self._store)
        for idx, title in enumerate(("Từ viết tắt", "Cụm từ thay thế")):
            renderer = Gtk.CellRendererText()
            col = Gtk.TreeViewColumn(title, renderer, text=idx)
            col.set_expand(idx == 1)
            tree.append_column(col)
        self._tree = tree

        scroll = Gtk.ScrolledWindow()
        scroll.set_policy(Gtk.PolicyType.AUTOMATIC, Gtk.PolicyType.AUTOMATIC)
        scroll.add(tree)
        macro_box.pack_start(scroll, True, True, 0)

        add_row = Gtk.Box(spacing=6)
        self._in_key = Gtk.Entry()
        self._in_key.set_placeholder_text("vd. vn")
        self._in_key.set_width_chars(10)
        self._in_val = Gtk.Entry()
        self._in_val.set_placeholder_text("vd. Việt Nam")
        btn_add = Gtk.Button(label="Thêm")
        btn_add.connect("clicked", self._on_add_macro)
        btn_del = Gtk.Button(label="Xóa chọn")
        btn_del.connect("clicked", self._on_del_macro)
        add_row.pack_start(self._in_key, False, False, 0)
        add_row.pack_start(self._in_val, True, True, 0)
        add_row.pack_start(btn_add, False, False, 0)
        add_row.pack_start(btn_del, False, False, 0)
        macro_box.pack_start(add_row, False, False, 0)

        # ---- Nút lưu / kiểm tra cập nhật / thu gọn xuống khay ----
        btn_bar = Gtk.Box(spacing=8)
        if not self._x11_active:
            btn_ibus = Gtk.Button(label="Kích hoạt bộ gõ IBus (Wayland)")
            btn_ibus.connect("clicked", self._on_activate_ibus)
            btn_bar.pack_start(btn_ibus, False, False, 0)

        self._btn_update = Gtk.Button(label="Kiểm tra cập nhật")
        self._btn_update.connect("clicked", self._on_click_update)
        btn_bar.pack_start(self._btn_update, False, False, 0)

        btn_bar.pack_start(Gtk.Box(), True, True, 0)

        btn_save = Gtk.Button(label="Lưu cài đặt")
        btn_save.get_style_context().add_class("suggested-action")
        btn_save.connect("clicked", self._on_save)
        btn_close = Gtk.Button(label="Thu gọn xuống khay")
        btn_close.connect("clicked", lambda *_: self.hide())
        btn_bar.pack_start(btn_close, False, False, 0)
        btn_bar.pack_start(btn_save, False, False, 0)
        vbox.pack_start(btn_bar, False, False, 0)

        self.connect("delete-event", lambda w, _e: (w.hide(), True)[1])
        self.load_from_core()

    def load_from_core(self) -> None:
        self._loading = True
        try:
            self._core.reload_if_changed(force=True)
            c = self._core.get_config()
            self._method.set_active(1 if c.method == 1 else 0)
            self._charset.set_active(c.charset if c.charset in (0, 1, 2) else 0)
            self._chk_enabled.set_active(bool(c.enabled))
            self._chk_modern.set_active(bool(c.modern_tone))
            self._chk_spell.set_active(bool(c.spell_check))
            self._chk_restore.set_active(bool(c.auto_restore_english))
            self._chk_free.set_active(bool(c.free_tone))
            self._chk_w.set_active(bool(c.telex_w_as_u_horn))
            self._chk_macro.set_active(bool(c.macro_enabled))
            self._chk_autostart.set_active(autostart.is_autostart_enabled())

            mode_str = "Tiếng Việt (V)" if c.enabled else "Tiếng Anh (E)"
            method_str = "VNI" if c.method == 1 else "Telex"
            example = "Tie6ng1 Vie6t5" if c.method == 1 else "Tieengs Vieetj"
            self._test_entry.set_placeholder_text(f"Thử gõ ({method_str}): {example} — Ctrl+Shift hoặc Alt+Z để đổi V/E")
            if self._x11_active:
                self._lbl_status.set_markup(
                    f"<b>✓ KeyPod đang chạy trực tiếp (X11) — {mode_str} · {method_str}</b>\n"
                    "<small>Mọi thay đổi được áp dụng ngay lập tức. Gõ tiếng Việt ở mọi ứng dụng!</small>"
                )
            else:
                self._lbl_status.set_markup(
                    f"<b>ℹ Chế độ IBus (Wayland) — {mode_str} · {method_str}</b>\n"
                    "<small>Bấm 'Kích hoạt bộ gõ IBus' bên dưới hoặc chọn KeyPod trong Cài đặt Bàn phím.</small>"
                )

            self._store.clear()
            for k, v in sorted(read_macros_from_ini().items()):
                self._store.append([k, v])
        finally:
            self._loading = False

    def _on_instant_change(self, *_args) -> None:
        if self._loading:
            return
        self._on_save(None)

    def _on_add_macro(self, _btn) -> None:
        k = self._in_key.get_text().strip()
        v = self._in_val.get_text().strip()
        if not k or not v:
            return
        for row in self._store:
            if row[0] == k:
                row[1] = v
                self._in_key.set_text("")
                self._in_val.set_text("")
                self._on_save(None)
                return
        self._store.append([k, v])
        self._in_key.set_text("")
        self._in_val.set_text("")
        self._on_save(None)

    def _on_del_macro(self, _btn) -> None:
        sel = self._tree.get_selection()
        model, it = sel.get_selected()
        if it is not None:
            model.remove(it)
            self._on_save(None)

    def _on_click_update(self, _btn) -> None:
        if self._on_check_update:
            self._on_check_update(True)

    def set_update_button_label(self, text: str, sensitive: bool = True) -> None:
        self._btn_update.set_label(text)
        self._btn_update.set_sensitive(sensitive)

    def _on_activate_ibus(self, _btn) -> None:
        msg = "Đã khởi động lại IBus và chọn KeyPod!"
        try:
            subprocess.run(["ibus", "restart"], check=False, timeout=5)
            subprocess.run(["ibus", "engine", "keypod"], check=False, timeout=5)
        except Exception as e:
            msg = f"Không tự gọi được ibus ({e}). Hãy chọn KeyPod trong Cài đặt Bàn phím."
        dlg = Gtk.MessageDialog(
            transient_for=self, flags=0, message_type=Gtk.MessageType.INFO,
            buttons=Gtk.ButtonsType.OK, text="Kích hoạt bộ gõ KeyPod",
        )
        dlg.format_secondary_text(msg)
        dlg.run()
        dlg.destroy()

    def _on_save(self, _btn) -> None:
        c = self._core.get_config()
        c.enabled = 1 if self._chk_enabled.get_active() else 0
        c.method = 1 if self._method.get_active() == 1 else 0
        c.charset = max(0, self._charset.get_active())
        c.modern_tone = 1 if self._chk_modern.get_active() else 0
        c.spell_check = 1 if self._chk_spell.get_active() else 0
        c.auto_restore_english = 1 if self._chk_restore.get_active() else 0
        c.free_tone = 1 if self._chk_free.get_active() else 0
        c.telex_w_as_u_horn = 1 if self._chk_w.get_active() else 0
        c.macro_enabled = 1 if self._chk_macro.get_active() else 0
        c.auto_start = 1 if self._chk_autostart.get_active() else 0
        self._core.set_config(c)

        macros = {row[0]: row[1] for row in self._store if row[0].strip()}
        self._core.set_macros(macros)
        self._core.save_config()
        autostart.set_autostart(bool(c.auto_start))
        self.load_from_core()
        self._on_change()


class KeyPodTray:
    def __init__(self):
        self._core = CoreEngine()
        if not default_config_path().is_file():
            self._core.save_config()

        self._x11_proc: Optional[subprocess.Popen] = None
        self._start_x11_daemon()
        atexit.register(self._stop_x11_daemon)

        self._updating = False
        self._latest_release: Optional[Dict] = None
        self._win = SettingsWindow(
            self._core,
            self._refresh_ui,
            x11_active=self._x11_proc is not None,
            on_check_update=self.check_for_updates,
        )
        self._menu = self._build_menu()

        if AppIndicator is not None:
            self._ind = AppIndicator.Indicator.new(
                "keypod-tray",
                str(ICONS_DIR / "keypod-vi.svg"),
                AppIndicator.IndicatorCategory.APPLICATION_STATUS,
            )
            self._ind.set_status(AppIndicator.IndicatorStatus.ACTIVE)
            self._ind.set_menu(self._menu)
            self._status_icon = None
        else:
            self._ind = None
            self._status_icon = Gtk.StatusIcon()
            self._status_icon.connect("activate", lambda *_: self._toggle_enabled())
            self._status_icon.connect("popup-menu", self._on_popup)

        self._refresh_ui()
        self._start_ipc_server()
        GLib.timeout_add(500, self._poll_config)
        GLib.timeout_add_seconds(12, self._schedule_background_update_check)

    def _start_x11_daemon(self) -> None:
        if not is_x11_session():
            return
        daemon = find_x11_daemon()
        if not daemon:
            return
        try:
            self._x11_proc = subprocess.Popen(
                [str(daemon)],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except OSError:
            self._x11_proc = None

    def _stop_x11_daemon(self) -> None:
        p = self._x11_proc
        self._x11_proc = None
        if p and p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                p.kill()

    def _start_ipc_server(self) -> None:
        sp = socket_path()
        try:
            if sp.exists():
                sp.unlink()
        except OSError:
            pass

        def serve():
            try:
                srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                srv.bind(str(sp))
                srv.listen(4)
                while True:
                    conn, _ = srv.accept()
                    with conn:
                        data = conn.recv(64).decode("utf-8", errors="ignore").strip()
                    if data == "show":
                        GLib.idle_add(self.show_settings)
                    elif data == "quit":
                        GLib.idle_add(self._quit)
                        break
            except OSError:
                pass

        t = threading.Thread(target=serve, daemon=True)
        t.start()

    def show_settings(self) -> bool:
        self._win.load_from_core()
        self._win.show_all()
        self._win.present()
        return False

    def _quit(self) -> None:
        self._stop_x11_daemon()
        try:
            sp = socket_path()
            if sp.exists():
                sp.unlink()
        except OSError:
            pass
        Gtk.main_quit()

    def _build_menu(self) -> Gtk.Menu:
        menu = Gtk.Menu()

        self._item_toggle = Gtk.MenuItem(label="Đang bật: Tiếng Việt (V)")
        self._item_toggle.connect("activate", lambda *_: self._toggle_enabled())
        menu.append(self._item_toggle)
        menu.append(Gtk.SeparatorMenuItem())

        item_telex = Gtk.MenuItem(label="Kiểu gõ: Telex")
        item_telex.connect("activate", lambda *_: self._set_method(0))
        item_vni = Gtk.MenuItem(label="Kiểu gõ: VNI")
        item_vni.connect("activate", lambda *_: self._set_method(1))
        menu.append(item_telex)
        menu.append(item_vni)
        menu.append(Gtk.SeparatorMenuItem())

        item_conv_tcvn = Gtk.MenuItem(label="Chuyển mã Clipboard: TCVN3 → Unicode")
        item_conv_tcvn.connect("activate", lambda *_: self._convert_clipboard(1, 0))
        item_conv_vni = Gtk.MenuItem(label="Chuyển mã Clipboard: VNI-Windows → Unicode")
        item_conv_vni.connect("activate", lambda *_: self._convert_clipboard(2, 0))
        menu.append(item_conv_tcvn)
        menu.append(item_conv_vni)
        menu.append(Gtk.SeparatorMenuItem())

        item_cfg = Gtk.MenuItem(label="Mở bảng điều khiển KeyPod…")
        item_cfg.connect("activate", lambda *_: self.show_settings())
        menu.append(item_cfg)

        self._item_update = Gtk.MenuItem(label=f"Kiểm tra cập nhật… (v{keypod_updater.get_current_version()})")
        self._item_update.connect("activate", lambda *_: self.check_for_updates(True))
        menu.append(self._item_update)

        item_quit = Gtk.MenuItem(label="Thoát KeyPod")
        item_quit.connect("activate", lambda *_: self._quit())
        menu.append(item_quit)

        menu.show_all()
        return menu

    def _on_popup(self, icon, button, time) -> None:
        self._menu.popup(None, None, Gtk.StatusIcon.position_menu, icon, button, time)

    def _toggle_enabled(self) -> None:
        c = self._core.get_config()
        c.enabled = 0 if c.enabled else 1
        self._core.set_config(c)
        self._core.save_config()
        self._refresh_ui()
        if self._win.get_visible():
            self._win.load_from_core()

    def _set_method(self, method: int) -> None:
        c = self._core.get_config()
        c.method = method
        self._core.set_config(c)
        self._core.save_config()
        self._refresh_ui()
        if self._win.get_visible():
            self._win.load_from_core()

    def _convert_clipboard(self, src: int, dst: int) -> None:
        cb = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
        text = cb.wait_for_text()
        if text:
            converted = self._core.convert_text(text, src, dst)
            cb.set_text(converted, -1)
            cb.store()

    def _schedule_background_update_check(self) -> bool:
        if keypod_updater.should_background_check():
            self.check_for_updates(interactive=False)
        return False

    def _open_update_progress(self, title: str, subtitle: str) -> Dict:
        dlg = Gtk.Window(type=Gtk.WindowType.TOPLEVEL)
        dlg.set_title("Cập nhật KeyPod")
        if self._win.get_visible():
            dlg.set_transient_for(self._win)
            dlg.set_position(Gtk.WindowPosition.CENTER_ON_PARENT)
        else:
            dlg.set_position(Gtk.WindowPosition.CENTER)
        dlg.set_resizable(False)
        dlg.set_deletable(False)
        dlg.set_default_size(390, 124)

        outer = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
        outer.set_border_width(18)

        head = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        spinner = Gtk.Spinner()
        spinner.start()
        lbl_title = Gtk.Label()
        lbl_title.set_markup(f"<b>{GLib.markup_escape_text(title)}</b>")
        lbl_title.set_xalign(0.0)
        lbl_title.set_line_wrap(True)
        head.pack_start(spinner, False, False, 0)
        head.pack_start(lbl_title, True, True, 0)
        outer.pack_start(head, False, False, 0)

        pbar = Gtk.ProgressBar()
        pbar.set_show_text(True)
        pbar.set_text("Đang xử lý…")
        outer.pack_start(pbar, False, False, 2)

        lbl_sub = Gtk.Label(label=subtitle)
        lbl_sub.set_xalign(0.0)
        lbl_sub.set_line_wrap(True)
        outer.pack_start(lbl_sub, False, False, 0)

        dlg.add(outer)
        dlg.show_all()

        st: Dict = {"win": dlg, "title": lbl_title, "sub": lbl_sub, "pbar": pbar, "spinner": spinner, "pulse_id": 0, "pulsing": True}

        def pulse_tick() -> bool:
            if not st["pulsing"] or not dlg.get_visible():
                st["pulse_id"] = 0
                return False
            pbar.pulse()
            return True

        st["pulse_id"] = GLib.timeout_add(90, pulse_tick)
        return st

    def _set_update_progress(self, st: Optional[Dict], title: Optional[str] = None, subtitle: Optional[str] = None, fraction: Optional[float] = None, text: Optional[str] = None) -> bool:
        if not st:
            return False
        win = st.get("win")
        if not win or not win.get_visible():
            return False
        if title is not None:
            st["title"].set_markup(f"<b>{GLib.markup_escape_text(title)}</b>")
        if subtitle is not None:
            st["sub"].set_text(subtitle)
        pbar: Gtk.ProgressBar = st["pbar"]
        if fraction is not None and fraction >= 0.0:
            st["pulsing"] = False
            pbar.set_fraction(max(0.0, min(1.0, fraction)))
            pbar.set_text(text or f"{int(fraction * 100)}%")
        else:
            st["pulsing"] = True
            if text is not None:
                pbar.set_text(text)
            if not st.get("pulse_id"):
                def pulse_tick() -> bool:
                    if not st["pulsing"] or not win.get_visible():
                        st["pulse_id"] = 0
                        return False
                    pbar.pulse()
                    return True
                st["pulse_id"] = GLib.timeout_add(90, pulse_tick)
        return False

    def _close_update_progress(self, st: Optional[Dict]) -> None:
        if not st:
            return
        st["pulsing"] = False
        pid = st.get("pulse_id", 0)
        if pid:
            try:
                GLib.source_remove(pid)
            except Exception:
                pass
            st["pulse_id"] = 0
        try:
            st["spinner"].stop()
            st["win"].destroy()
        except Exception:
            pass

    def check_for_updates(self, interactive: bool = True) -> None:
        if self._updating:
            return
        self._updating = True
        loading = None
        if interactive:
            self._win.set_update_button_label("Đang kiểm tra…", False)
            loading = self._open_update_progress(
                "Đang kiểm tra cập nhật KeyPod…",
                "Đang kết nối tới máy chủ phát hành, vui lòng chờ giây lát.",
            )

        def worker():
            try:
                info = keypod_updater.fetch_latest_release()
                keypod_updater.save_meta({"last_check": time.time()})
                GLib.idle_add(self._on_update_checked, info, None, interactive, loading)
            except Exception as exc:
                GLib.idle_add(self._on_update_checked, None, str(exc), interactive, loading)

        threading.Thread(target=worker, daemon=True).start()

    def _on_update_checked(self, info: Optional[Dict], err: Optional[str], interactive: bool, loading: Optional[Dict] = None) -> bool:
        self._close_update_progress(loading)
        self._updating = False
        self._win.set_update_button_label("Kiểm tra cập nhật", True)

        if err or not info:
            if interactive:
                dlg = Gtk.MessageDialog(
                    transient_for=self._win if self._win.get_visible() else None,
                    flags=0,
                    message_type=Gtk.MessageType.WARNING,
                    buttons=Gtk.ButtonsType.NONE,
                    text="Không kiểm tra được cập nhật KeyPod",
                )
                dlg.format_secondary_text(f"{err or 'Lỗi mạng'}\n\nBạn có thể mở trang tải để kiểm tra thủ công.")
                dlg.add_button("Mở trang tải về", 1)
                dlg.add_button("Đóng", Gtk.ResponseType.CLOSE)
                if dlg.run() == 1:
                    keypod_updater.open_download_page()
                dlg.destroy()
            return False

        self._latest_release = info
        if not info.get("update_available"):
            if interactive:
                dlg = Gtk.MessageDialog(
                    transient_for=self._win if self._win.get_visible() else None,
                    flags=0,
                    message_type=Gtk.MessageType.INFO,
                    buttons=Gtk.ButtonsType.OK,
                    text=f"KeyPod đã là phiên bản mới nhất (v{info['current_version']})",
                )
                dlg.format_secondary_text("Không có bản phát hành nào mới hơn.")
                dlg.run()
                dlg.destroy()
            return False

        latest = info["latest_version"]
        self._item_update.set_label(f"Cập nhật KeyPod v{latest}…")
        self._win.set_update_button_label(f"Cập nhật v{latest}", True)

        if not interactive:
            skipped = keypod_updater.load_meta().get("skipped_version")
            if skipped == latest:
                return False

        dlg = Gtk.MessageDialog(
            transient_for=self._win if self._win.get_visible() else None,
            flags=0,
            message_type=Gtk.MessageType.INFO,
            buttons=Gtk.ButtonsType.NONE,
            text=f"Đã có bản KeyPod v{latest}!",
        )
        notes = f"\n\nGhi chú phiên bản:\n{info['release_notes']}" if info.get("release_notes") else ""
        dlg.format_secondary_text(
            f"Phiên bản hiện tại: v{info['current_version']}\nPhiên bản mới: v{latest}{notes}"
        )
        dlg.add_button("Tải & Cập nhật ngay", 1)
        if not interactive:
            dlg.add_button("Bỏ qua bản này", 2)
        else:
            dlg.add_button("Mở trang tải về", 3)
        dlg.add_button("Để sau", Gtk.ResponseType.CANCEL)
        resp = dlg.run()
        dlg.destroy()

        if resp == 1:
            self._download_and_install(info)
        elif resp == 2:
            keypod_updater.save_meta({"skipped_version": latest})
        elif resp == 3:
            keypod_updater.open_download_page(info.get("release_url") or keypod_updater.DOWNLOAD_PAGE)
        return False

    def _download_and_install(self, info: Dict) -> None:
        asset = info.get("asset")
        if not asset:
            keypod_updater.open_download_page(info.get("release_url") or keypod_updater.DOWNLOAD_PAGE)
            return

        self._updating = True
        self._win.set_update_button_label("Đang tải cập nhật…", False)
        latest = info.get("latest_version", "")
        prog = self._open_update_progress(
            f"Đang tải KeyPod v{latest}…",
            f"Tệp: {asset['name']}",
        )

        def on_prog(received: int, total: int) -> None:
            if total > 0:
                frac = min(1.0, received / total)
                GLib.idle_add(
                    self._set_update_progress,
                    prog,
                    f"Đang tải KeyPod v{latest}…",
                    f"{asset['name']} ({received / 1024.0:.0f} / {total / 1024.0:.0f} KB)",
                    frac,
                    f"{int(frac * 100)}%",
                )

        def worker():
            try:
                deb_path = keypod_updater.download_deb(asset, on_progress=on_prog)
                GLib.idle_add(self._win.set_update_button_label, "Đang cài đặt…", False)
                GLib.idle_add(
                    self._set_update_progress,
                    prog,
                    f"Đang cài đặt KeyPod v{latest}…",
                    "Vui lòng nhập mật khẩu quản trị nếu hệ thống yêu cầu.\nKeyPod sẽ tự khởi động lại sau khi cài xong.",
                    None,
                    "Đang cài đặt…",
                )
                ok, msg = keypod_updater.install_deb(deb_path)
                GLib.idle_add(self._on_install_done, ok, msg, prog)
            except Exception as exc:
                GLib.idle_add(self._on_install_done, False, f"Tải hoặc cài đặt thất bại: {exc}", prog)

        threading.Thread(target=worker, daemon=True).start()

    def _on_install_done(self, ok: bool, msg: str, prog: Optional[Dict] = None) -> bool:
        self._close_update_progress(prog)
        self._updating = False
        self._win.set_update_button_label("Kiểm tra cập nhật", True)
        if ok:
            # postinst của gói .deb KeyPod tự khởi động lại KeyPod mới
            return False
        dlg = Gtk.MessageDialog(
            transient_for=self._win if self._win.get_visible() else None,
            flags=0,
            message_type=Gtk.MessageType.INFO,
            buttons=Gtk.ButtonsType.OK,
            text="Cập nhật KeyPod",
        )
        dlg.format_secondary_text(msg)
        dlg.run()
        dlg.destroy()
        return False

    def _poll_config(self) -> bool:
        if self._core.reload_if_changed():
            self._refresh_ui()
            if self._win.get_visible():
                self._win.load_from_core()
        return True

    def _refresh_ui(self) -> None:
        c = self._core.get_config()
        vi = bool(c.enabled)
        method = "VNI" if c.method == 1 else "Telex"
        icon_file = str(ICONS_DIR / ("keypod-vi.svg" if vi else "keypod-en.svg"))
        label = f"Đang bật: Tiếng Việt ({method}) — bấm để sang Anh" if vi else "Đang tắt: Tiếng Anh (E) — bấm để bật Việt"
        self._item_toggle.set_label(label)
        if self._ind is not None:
            self._ind.set_icon_full(icon_file, "KeyPod")
            self._ind.set_label("V" if vi else "E", "V")
        elif self._status_icon is not None:
            self._status_icon.set_from_file(icon_file)
            self._status_icon.set_tooltip_text(f"KeyPod — {'Tiếng Việt' if vi else 'Tiếng Anh'} ({method})")


def main() -> None:
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    background = "--background" in sys.argv
    if notify_existing_instance("show" if not background else "ping"):
        return

    tray = KeyPodTray()
    signal.signal(signal.SIGTERM, lambda *_: GLib.idle_add(tray._quit))
    # Mở cửa sổ Cài đặt ngay trừ khi chạy nền lúc máy khởi động (--background)
    if not background:
        tray.show_settings()
    Gtk.main()


if __name__ == "__main__":
    main()
