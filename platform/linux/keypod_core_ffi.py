#!/usr/bin/env python3
"""Cầu nối ctypes gọi lõi C++ libkeypod_core.so cho Linux (IBus & Tray UI)."""
import ctypes
import os
from pathlib import Path
from typing import Dict, Optional, Tuple


class KeyPodResult(ctypes.Structure):
    _fields_ = [
        ("handled", ctypes.c_int32),
        ("backspace_count", ctypes.c_int32),
        ("text", ctypes.c_char * 512),
    ]


class KeyPodConfig(ctypes.Structure):
    _fields_ = [
        ("enabled", ctypes.c_int32),
        ("method", ctypes.c_int32),
        ("charset", ctypes.c_int32),
        ("modern_tone", ctypes.c_int32),
        ("spell_check", ctypes.c_int32),
        ("auto_restore_english", ctypes.c_int32),
        ("free_tone", ctypes.c_int32),
        ("telex_w_as_u_horn", ctypes.c_int32),
        ("macro_enabled", ctypes.c_int32),
        ("auto_start", ctypes.c_int32),
        ("per_app_mode", ctypes.c_int32),
    ]


def default_config_path() -> Path:
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(xdg) if xdg else Path.home() / ".config"
    return base / "keypod" / "config.ini"


def find_core_library() -> Path:
    env_lib = os.environ.get("KEYPOD_CORE_LIB")
    if env_lib and Path(env_lib).is_file():
        return Path(env_lib)
    here = Path(__file__).resolve().parent
    candidates = [
        here.parent.parent / "build" / "libkeypod_core.so",
        here / "libkeypod_core.so",
        Path("/usr/lib/keypod/libkeypod_core.so"),
        Path.home() / ".local" / "lib" / "keypod" / "libkeypod_core.so",
        Path("/usr/local/lib/libkeypod_core.so"),
        Path("/usr/lib/libkeypod_core.so"),
    ]
    for p in candidates:
        if p.is_file():
            return p
    raise FileNotFoundError(
        "Không tìm thấy libkeypod_core.so. Hãy chạy 'make' hoặc 'scripts/install-linux.sh'."
    )


def _load_lib() -> ctypes.CDLL:
    lib = ctypes.CDLL(str(find_core_library()))
    lib.keypod_create.restype = ctypes.c_void_p
    lib.keypod_destroy.argtypes = [ctypes.c_void_p]
    lib.keypod_reset.argtypes = [ctypes.c_void_p]
    lib.keypod_get_config.argtypes = [ctypes.c_void_p, ctypes.POINTER(KeyPodConfig)]
    lib.keypod_set_config.argtypes = [ctypes.c_void_p, ctypes.POINTER(KeyPodConfig)]
    lib.keypod_load_config_file.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.keypod_load_config_file.restype = ctypes.c_int32
    lib.keypod_save_config_file.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.keypod_save_config_file.restype = ctypes.c_int32
    lib.keypod_set_macro.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.keypod_clear_macros.argtypes = [ctypes.c_void_p]
    lib.keypod_process_char.argtypes = [ctypes.c_void_p, ctypes.c_char]
    lib.keypod_process_char.restype = KeyPodResult
    lib.keypod_process_backspace.argtypes = [ctypes.c_void_p]
    lib.keypod_process_backspace.restype = KeyPodResult
    lib.keypod_process_word_break.argtypes = [ctypes.c_void_p, ctypes.c_char]
    lib.keypod_process_word_break.restype = KeyPodResult
    lib.keypod_restore_raw.argtypes = [ctypes.c_void_p]
    lib.keypod_restore_raw.restype = KeyPodResult
    lib.keypod_current_word.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int32]
    lib.keypod_current_word.restype = ctypes.c_int32
    lib.keypod_convert_text.argtypes = [
        ctypes.c_char_p, ctypes.c_int32, ctypes.c_int32, ctypes.c_char_p, ctypes.c_int32
    ]
    lib.keypod_convert_text.restype = ctypes.c_int32
    return lib


class CoreEngine:
    def __init__(self, config_path: Optional[Path] = None):
        self._lib = _load_lib()
        self._ptr = self._lib.keypod_create()
        self._cfg_path = config_path or default_config_path()
        self._last_mtime: float = -1.0
        self.reload_if_changed(force=True)

    def close(self) -> None:
        if getattr(self, "_ptr", None):
            self._lib.keypod_destroy(self._ptr)
            self._ptr = None

    def __del__(self):
        self.close()

    def reload_if_changed(self, force: bool = False) -> bool:
        try:
            st = self._cfg_path.stat()
            mtime = st.st_mtime
        except OSError:
            mtime = 0.0
        if force or mtime != self._last_mtime:
            self._last_mtime = mtime
            self._lib.keypod_load_config_file(self._ptr, str(self._cfg_path).encode("utf-8"))
            return True
        return False

    def get_config(self) -> KeyPodConfig:
        c = KeyPodConfig()
        self._lib.keypod_get_config(self._ptr, ctypes.byref(c))
        return c

    def set_config(self, cfg: KeyPodConfig) -> None:
        self._lib.keypod_set_config(self._ptr, ctypes.byref(cfg))

    def save_config(self) -> bool:
        ok = bool(self._lib.keypod_save_config_file(self._ptr, str(self._cfg_path).encode("utf-8")))
        try:
            self._last_mtime = self._cfg_path.stat().st_mtime
        except OSError:
            pass
        return ok

    def set_macros(self, macros: Dict[str, str]) -> None:
        self._lib.keypod_clear_macros(self._ptr)
        for k, v in macros.items():
            if k.strip():
                self._lib.keypod_set_macro(self._ptr, k.strip().encode("utf-8"), v.encode("utf-8"))

    def reset(self) -> None:
        self._lib.keypod_reset(self._ptr)

    def process_char(self, ch: str) -> Tuple[bool, int, str]:
        r = self._lib.keypod_process_char(self._ptr, ch.encode("ascii"))
        return bool(r.handled), int(r.backspace_count), r.text.decode("utf-8", errors="replace")

    def process_backspace(self) -> Tuple[bool, int, str]:
        r = self._lib.keypod_process_backspace(self._ptr)
        return bool(r.handled), int(r.backspace_count), r.text.decode("utf-8", errors="replace")

    def process_word_break(self, delim: str = "") -> Tuple[bool, int, str]:
        b = delim.encode("ascii") if delim else b"\x00"
        r = self._lib.keypod_process_word_break(self._ptr, b)
        return bool(r.handled), int(r.backspace_count), r.text.decode("utf-8", errors="replace")

    def restore_raw(self) -> Tuple[bool, int, str]:
        r = self._lib.keypod_restore_raw(self._ptr)
        return bool(r.handled), int(r.backspace_count), r.text.decode("utf-8", errors="replace")

    def current_word(self) -> str:
        buf = ctypes.create_string_buffer(512)
        n = self._lib.keypod_current_word(self._ptr, buf, 512)
        return buf.raw[:n].decode("utf-8", errors="replace")

    def convert_text(self, text: str, from_charset: int, to_charset: int) -> str:
        raw = text.encode("utf-8")
        cap = max(len(raw) * 4 + 64, 1024)
        buf = ctypes.create_string_buffer(cap)
        n = self._lib.keypod_convert_text(raw, from_charset, to_charset, buf, cap)
        return buf.raw[:n].decode("utf-8", errors="replace")


def read_macros_from_ini(path: Optional[Path] = None) -> Dict[str, str]:
    p = path or default_config_path()
    macros: Dict[str, str] = {}
    if not p.is_file():
        return {"vn": "Việt Nam"}
    in_macros = False
    for line in p.read_text(encoding="utf-8", errors="replace").splitlines():
        t = line.strip()
        if not t or t.startswith("#") or t.startswith(";"):
            continue
        if t.startswith("[") and t.endswith("]"):
            in_macros = t[1:-1].strip().lower() == "macros"
            continue
        if in_macros and "=" in t:
            k, v = t.split("=", 1)
            if k.strip():
                macros[k.strip()] = v.strip()
    return macros
