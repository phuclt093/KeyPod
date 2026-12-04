#!/usr/bin/env python3
"""
KeyPod System Tray & Cài đặt GTK3 cho Linux.
- Biểu tượng V (đỏ) / E (xanh) trên khay hệ thống (AyatanaAppIndicator3 hoặc Gtk.StatusIcon).
- Chỉnh trực tiếp cấu hình Telex/VNI, Bảng mã, Dấu kiểu mới/cũ, Tự khôi phục tiếng Anh, Gõ tắt.
- Bật/tắt tự khởi động cùng hệ thống (~/.config/autostart/keypod.desktop).
- Chuyển mã nhanh Clipboard (TCVN3 / VNI-Windows → Unicode).
"""
import signal
import subprocess
import sys
from pathlib import Path

import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, Gtk

try:
    gi.require_version("AyatanaAppIndicator3", "0.1")
    from gi.repository import AyatanaAppIndicator3 as AppIndicator
except Exception:
    AppIndicator = None

sys.path.insert(0, str(Path(__file__).resolve().parent))
import autostart
from keypod_core_ffi import CoreEngine, default_config_path, read_macros_from_ini

ICONS_DIR = Path(__file__).resolve().parent / "icons"


class SettingsWindow(Gtk.Window):
    def __init__(self, core: CoreEngine, on_change):
        super().__init__(title="Cài đặt KeyPod — Bộ gõ tiếng Việt")
        self._core = core
        self._on_change = on_change
        self.set_default_size(460, 480)
        self.set_border_width(12)
        self.set_position(Gtk.WindowPosition.CENTER)

        vbox = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
        self.add(vbox)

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
        grid.attach(Gtk.Label(label="Kiểu gõ:", xalign=0), 0, 0, 1, 1)
        grid.attach(self._method, 1, 0, 1, 1)

        self._charset = Gtk.ComboBoxText()
        self._charset.append_text("Unicode (dựng sẵn — khuyên dùng)")
        self._charset.append_text("TCVN3 (ABC / .VnTime)")
        self._charset.append_text("VNI-Windows (VNI-Times)")
        grid.attach(Gtk.Label(label="Bảng mã:", xalign=0), 0, 1, 1, 1)
        grid.attach(self._charset, 1, 1, 1, 1)

        self._chk_enabled = Gtk.CheckButton(label="Bật gõ tiếng Việt (Alt+Z để đổi nhanh V/E)")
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

        # ---- Nút kích hoạt IBus nhanh + lưu / đóng ----
        btn_bar = Gtk.Box(spacing=8)
        btn_ibus = Gtk.Button(label="Kích hoạt bộ gõ IBus ngay")
        btn_ibus.set_tooltip_text("Khởi động lại IBus và chọn KeyPod làm nguồn gõ tiếng Việt")
        btn_ibus.connect("clicked", self._on_activate_ibus)
        btn_bar.pack_start(btn_ibus, False, False, 0)

        spacer = Gtk.Box()
        btn_bar.pack_start(spacer, True, True, 0)

        btn_save = Gtk.Button(label="Lưu cài đặt")
        btn_save.get_style_context().add_class("suggested-action")
        btn_save.connect("clicked", self._on_save)
        btn_close = Gtk.Button(label="Đóng")
        btn_close.connect("clicked", lambda *_: self.hide())
        btn_bar.pack_start(btn_close, False, False, 0)
        btn_bar.pack_start(btn_save, False, False, 0)
        vbox.pack_start(btn_bar, False, False, 0)

        self.connect("delete-event", lambda w, _e: (w.hide(), True)[1])
        self.load_from_core()

    def load_from_core(self) -> None:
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

        self._store.clear()
        for k, v in sorted(read_macros_from_ini().items()):
            self._store.append([k, v])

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
                return
        self._store.append([k, v])
        self._in_key.set_text("")
        self._in_val.set_text("")

    def _on_del_macro(self, _btn) -> None:
        sel = self._tree.get_selection()
        model, it = sel.get_selected()
        if it is not None:
            model.remove(it)

    def _on_activate_ibus(self, _btn) -> None:
        msg = "Đã khởi động lại IBus và kích hoạt bộ gõ KeyPod!"
        try:
            subprocess.run(["ibus", "restart"], check=False, timeout=5)
            subprocess.run(["ibus", "engine", "keypod"], check=False, timeout=5)
        except Exception as e:
            msg = f"Không tự gọi được ibus ({e}). Bạn có thể chọn KeyPod thủ công trong Cài đặt Bàn phím."
        dlg = Gtk.MessageDialog(
            transient_for=self,
            flags=0,
            message_type=Gtk.MessageType.INFO,
            buttons=Gtk.ButtonsType.OK,
            text="Kích hoạt bộ gõ KeyPod",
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
        self._on_change()
        self.hide()


class KeyPodTray:
    def __init__(self):
        self._core = CoreEngine()
        # Tạo file cấu hình lần đầu nếu chưa có
        if not default_config_path().is_file():
            self._core.save_config()
        self._win = SettingsWindow(self._core, self._refresh_ui)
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
        # Đồng bộ lại khi IBus đổi trạng thái V/E qua phím tắt Alt+Z
        GLib.timeout_add(700, self._poll_config)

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

        item_cfg = Gtk.MenuItem(label="Cài đặt KeyPod…")
        item_cfg.connect("activate", lambda *_: (self._win.load_from_core(), self._win.show_all(), self._win.present()))
        menu.append(item_cfg)

        item_quit = Gtk.MenuItem(label="Thoát KeyPod")
        item_quit.connect("activate", lambda *_: Gtk.main_quit())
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

    def _set_method(self, method: int) -> None:
        c = self._core.get_config()
        c.method = method
        self._core.set_config(c)
        self._core.save_config()
        self._refresh_ui()

    def _convert_clipboard(self, src: int, dst: int) -> None:
        cb = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
        text = cb.wait_for_text()
        if text:
            converted = self._core.convert_text(text, src, dst)
            cb.set_text(converted, -1)
            cb.store()

    def _poll_config(self) -> bool:
        if self._core.reload_if_changed():
            self._refresh_ui()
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
    tray = KeyPodTray()
    if "--settings" in sys.argv:
        tray._win.load_from_core()
        tray._win.show_all()
        tray._win.present()
    Gtk.main()


if __name__ == "__main__":
    main()
