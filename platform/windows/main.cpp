// KeyPod cho Windows — Native Win32 (0 phụ thuộc ngoài, giao diện Cài đặt + System Tray chuẩn Win10/11)
// Giấy phép: MIT License
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <cwchar>
#include <cwctype>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "keypod_core.hpp"

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_APP_SYNC_UI = WM_APP + 2;
constexpr UINT WM_APP_SAVE_AND_SYNC = WM_APP + 3;
constexpr UINT_PTR IDT_TRAY_RETRY = 1;
constexpr ULONG_PTR KEYPOD_EVENT_TAG = 0x4B504F44;  // "KPOD"
constexpr wchar_t MAIN_WND_CLASS[] = L"KeyPodMainClass";

enum MenuId : UINT {
  IDM_OPEN_UI = 1000,
  IDM_TOGGLE = 1001,
  IDM_TELEX,
  IDM_VNI,
  IDM_UNICODE,
  IDM_TCVN3,
  IDM_VNIWIN,
  IDM_MODERN_TONE,
  IDM_AUTO_RESTORE,
  IDM_PER_APP,
  IDM_MACRO,
  IDM_CONV_TCVN3,
  IDM_CONV_VNI,
  IDM_AUTOSTART,
  IDM_OPEN_CONFIG,
  IDM_EXIT,
};

enum CtrlId : int {
  IDC_LBL_STATUS = 2001,
  IDC_BTN_TOGGLE_VE,
  IDC_EDIT_TEST,
  IDC_CMB_METHOD,
  IDC_CMB_CHARSET,
  IDC_CHK_ENABLED,
  IDC_CHK_MODERN_TONE,
  IDC_CHK_SPELL_CHECK,
  IDC_CHK_AUTO_RESTORE,
  IDC_CHK_FREE_TONE,
  IDC_CHK_TELEX_W,
  IDC_CHK_PER_APP,
  IDC_CHK_MACRO,
  IDC_CHK_AUTOSTART,
  IDC_LBL_ADMIN_NOTE,
  IDC_BTN_OPEN_CONFIG,
  IDC_BTN_HIDE_TRAY,
  IDC_BTN_EXIT,
};

HWND g_hwnd = nullptr;
HHOOK g_kbd_hook = nullptr;
HHOOK g_mouse_hook = nullptr;
HICON g_icon_vi = nullptr;
HICON g_icon_en = nullptr;
HFONT g_font_normal = nullptr;
HFONT g_font_bold = nullptr;
NOTIFYICONDATAW g_nid{};
bool g_tray_added = false;
int g_tray_retries = 0;
UINT g_msg_taskbar_created = 0;
UINT g_msg_show_window = 0;
UINT g_dpi = 96;
bool g_syncing_ui = false;
bool g_is_elevated = false;

keypod::Engine g_engine;
HWND g_last_fg = nullptr;
std::unordered_map<std::wstring, bool> g_app_modes;
bool g_ctrl_shift_armed = false;

// Các handle control trên cửa sổ Cài đặt
HWND g_lbl_status = nullptr;
HWND g_btn_toggle_ve = nullptr;
HWND g_edit_test = nullptr;
HWND g_cmb_method = nullptr;
HWND g_cmb_charset = nullptr;
HWND g_chk_enabled = nullptr;
HWND g_chk_modern = nullptr;
HWND g_chk_spell = nullptr;
HWND g_chk_restore = nullptr;
HWND g_chk_free = nullptr;
HWND g_chk_telex_w = nullptr;
HWND g_chk_per_app = nullptr;
HWND g_chk_macro = nullptr;
HWND g_chk_autostart = nullptr;

int S(int px) {
  return MulDiv(px, static_cast<int>(g_dpi), 96);
}

HMENU ctrl_id(int id) {
  return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id));
}

std::wstring utf8_to_wide(const std::string& s) {
  if (s.empty()) return {};
  int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(len, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), len);
  return w;
}

std::string wide_to_utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
  return s;
}

bool check_is_elevated() {
  HANDLE tok = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
  TOKEN_ELEVATION elev{};
  DWORD sz = 0;
  bool result = GetTokenInformation(tok, TokenElevation, &elev, sizeof(elev), &sz) && elev.TokenIsElevated != 0;
  CloseHandle(tok);
  return result;
}

UINT detect_dpi(HWND hwnd) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
    auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(u32, "GetDpiForWindow"));
    if (fn && hwnd) {
      UINT d = fn(hwnd);
      if (d >= 96) return d;
    }
  }
  HDC dc = GetDC(nullptr);
  UINT d = dc ? static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX)) : 96;
  if (dc) ReleaseDC(nullptr, dc);
  return d >= 96 ? d : 96;
}

void allow_uipi_message(HWND hwnd, UINT msg) {
  if (!hwnd || !msg) return;
  using ChangeWindowMessageFilterExFn = BOOL(WINAPI*)(HWND, UINT, DWORD, PCHANGEFILTERSTRUCT);
  if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
    auto fn = reinterpret_cast<ChangeWindowMessageFilterExFn>(GetProcAddress(u32, "ChangeWindowMessageFilterEx"));
    if (fn) {
      fn(hwnd, msg, MSGFLT_ALLOW, nullptr);
    }
  }
}

// Tạo icon 32x32 chữ V (đỏ) hoặc E (xanh) trực tiếp bằng GDI (có GdiFlush + mask khởi tạo sạch)
HICON create_badge_icon(wchar_t letter, COLORREF bg_color) {
  const int sz = 32;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);

  BITMAPV5HEADER bi{};
  bi.bV5Size = sizeof(bi);
  bi.bV5Width = sz;
  bi.bV5Height = -sz;
  bi.bV5Planes = 1;
  bi.bV5BitCount = 32;
  bi.bV5Compression = BI_BITFIELDS;
  bi.bV5RedMask = 0x00FF0000;
  bi.bV5GreenMask = 0x0000FF00;
  bi.bV5BlueMask = 0x000000FF;
  bi.bV5AlphaMask = 0xFF000000;

  void* bits = nullptr;
  HBITMAP color_bmp = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bits) {
    std::memset(bits, 0, static_cast<size_t>(sz) * sz * 4);
  }

  // Mask 1-bpp khởi tạo toàn 0 (dùng kênh alpha từ color_bmp 32-bit)
  std::vector<BYTE> mask_bits(static_cast<size_t>(sz) * 4, 0);
  HBITMAP mask_bmp = CreateBitmap(sz, sz, 1, 1, mask_bits.data());

  HGDIOBJ old_bmp = SelectObject(mem, color_bmp);

  HBRUSH brush = CreateSolidBrush(bg_color);
  HPEN pen = CreatePen(PS_SOLID, 1, bg_color);
  HGDIOBJ old_brush = SelectObject(mem, brush);
  HGDIOBJ old_pen = SelectObject(mem, pen);
  RoundRect(mem, 1, 1, sz - 1, sz - 1, 8, 8);

  HFONT font = CreateFontW(22, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                           DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  HGDIOBJ old_font = SelectObject(mem, font);
  SetBkMode(mem, TRANSPARENT);
  SetTextColor(mem, RGB(255, 255, 255));
  RECT rc{0, 0, sz, sz};
  wchar_t txt[2] = {letter, 0};
  DrawTextW(mem, txt, 1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

  // Bắt buộc flush GDI trước khi đọc/ghi trực tiếp bộ nhớ DIBSection
  GdiFlush();

  if (bits) {
    auto* px = static_cast<uint32_t*>(bits);
    for (int i = 0; i < sz * sz; ++i) {
      if ((px[i] & 0x00FFFFFF) != 0) {
        px[i] |= 0xFF000000;
      }
    }
  }

  SelectObject(mem, old_font);
  SelectObject(mem, old_pen);
  SelectObject(mem, old_brush);
  SelectObject(mem, old_bmp);
  DeleteObject(font);
  DeleteObject(pen);
  DeleteObject(brush);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);

  ICONINFO ii{};
  ii.fIcon = TRUE;
  ii.hbmColor = color_bmp;
  ii.hbmMask = mask_bmp;
  HICON icon = CreateIconIndirect(&ii);
  DeleteObject(color_bmp);
  DeleteObject(mask_bmp);
  return icon;
}

// Đọc / ghi Registry HKCU\...\Run để tự khởi động cùng Windows (không cần Admin)
bool is_autostart_enabled() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return false;
  }
  DWORD type = 0, size = 0;
  LONG r = RegQueryValueExW(key, L"KeyPod", nullptr, &type, nullptr, &size);
  RegCloseKey(key);
  return r == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > 2;
}

bool set_autostart(bool enable) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &key) != ERROR_SUCCESS) {
    return false;
  }
  LONG r = ERROR_SUCCESS;
  if (enable) {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = std::wstring(L"\"") + exe + L"\" --background";
    r = RegSetValueExW(key, L"KeyPod", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
  } else {
    r = RegDeleteValueW(key, L"KeyPod");
    if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
  }
  RegCloseKey(key);
  return r == ERROR_SUCCESS;
}

std::wstring foreground_app_name(HWND fg) {
  if (!fg) return {};
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (!pid) return {};
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return {};
  wchar_t buf[MAX_PATH]{};
  DWORD sz = MAX_PATH;
  std::wstring name;
  if (QueryFullProcessImageNameW(h, 0, buf, &sz)) {
    std::wstring full(buf, sz);
    auto slash = full.find_last_of(L"\\/");
    name = (slash != std::wstring::npos) ? full.substr(slash + 1) : full;
  }
  CloseHandle(h);
  return name;
}

void format_tray_tip(wchar_t* dst, size_t count) {
  bool vi = g_engine.enabled();
  const wchar_t* method = (g_engine.config().method == keypod::InputMethod::VNI) ? L"VNI" : L"Telex";
  swprintf_s(dst, count, L"KeyPod — %s (%s)", vi ? L"Tiếng Việt" : L"Tiếng Anh", method);
}

bool add_tray_icon(bool show_balloon) {
  if (!g_hwnd) return false;
  std::memset(&g_nid, 0, sizeof(g_nid));
  g_nid.cbSize = sizeof(NOTIFYICONDATAW);
  g_nid.hWnd = g_hwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = g_engine.enabled() ? g_icon_vi : g_icon_en;
  format_tray_tip(g_nid.szTip, ARRAYSIZE(g_nid.szTip));
  if (show_balloon) {
    g_nid.uFlags |= NIF_INFO;
    wcscpy_s(g_nid.szInfoTitle, L"KeyPod đang chạy");
    wcscpy_s(g_nid.szInfo, L"Bấm chuột trái để đổi V/E (Ctrl+Shift / Alt+Z). Nhấp đúp hoặc chuột phải để mở cài đặt.");
    g_nid.dwInfoFlags = NIIF_INFO;
  }
  if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
    g_tray_added = true;
    g_tray_retries = 0;
    KillTimer(g_hwnd, IDT_TRAY_RETRY);
    return true;
  }
  g_tray_added = false;
  if (g_tray_retries < 15) {
    SetTimer(g_hwnd, IDT_TRAY_RETRY, 1000, nullptr);
  }
  return false;
}

void update_tray() {
  if (!g_hwnd) return;
  HICON cur_icon = g_engine.enabled() ? g_icon_vi : g_icon_en;
  SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(cur_icon));
  SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(cur_icon));

  if (!g_tray_added) {
    add_tray_icon(false);
    return;
  }
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  g_nid.hIcon = cur_icon;
  format_tray_tip(g_nid.szTip, ARRAYSIZE(g_nid.szTip));
  if (!Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
    g_tray_added = false;
    add_tray_icon(false);
  }
}

void sync_ui_from_config() {
  if (!g_hwnd || !g_lbl_status) return;
  g_syncing_ui = true;

  const auto& c = g_engine.config();
  const wchar_t* method_txt = (c.method == keypod::InputMethod::VNI) ? L"VNI" : L"Telex";
  wchar_t status[256]{};
  if (!g_kbd_hook) {
    wcscpy_s(status, L"Cảnh báo: Không gắn được Keyboard Hook! Hãy thử chạy lại bằng Run as administrator.");
  } else if (c.enabled) {
    swprintf_s(status, L"Trạng thái: ĐANG BẬT Tiếng Việt [V] — Kiểu gõ %s", method_txt);
  } else {
    swprintf_s(status, L"Trạng thái: Đang tắt — Tiếng Anh [E] (bấm Ctrl+Shift hoặc Alt+Z để bật)");
  }
  SetWindowTextW(g_lbl_status, status);
  SetWindowTextW(g_btn_toggle_ve, c.enabled ? L"Đang bật: V" : L"Đang tắt: E");

  SendMessageW(g_cmb_method, CB_SETCURSEL, c.method == keypod::InputMethod::VNI ? 1 : 0, 0);
  int cs_idx = 0;
  if (c.charset == keypod::Charset::TCVN3) cs_idx = 1;
  else if (c.charset == keypod::Charset::VNIWindows) cs_idx = 2;
  SendMessageW(g_cmb_charset, CB_SETCURSEL, cs_idx, 0);

  auto set_chk = [](HWND h, bool on) {
    if (h) SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
  };
  set_chk(g_chk_enabled, c.enabled);
  set_chk(g_chk_modern, c.modern_tone);
  set_chk(g_chk_spell, c.spell_check);
  set_chk(g_chk_restore, c.auto_restore_english);
  set_chk(g_chk_free, c.free_tone);
  set_chk(g_chk_telex_w, c.telex_w_as_u_horn);
  set_chk(g_chk_per_app, c.per_app_mode);
  set_chk(g_chk_macro, c.macro_enabled);
  set_chk(g_chk_autostart, is_autostart_enabled());

  g_syncing_ui = false;
}

void show_main_window() {
  if (!g_hwnd) return;
  sync_ui_from_config();
  if (IsIconic(g_hwnd)) {
    ShowWindow(g_hwnd, SW_RESTORE);
  } else {
    ShowWindow(g_hwnd, SW_SHOW);
  }
  SetForegroundWindow(g_hwnd);
  BringWindowToTop(g_hwnd);
}

void sync_foreground_app() {
  HWND fg = GetForegroundWindow();
  if (fg == g_last_fg) return;
  g_last_fg = fg;
  g_engine.reset();
  if (!g_engine.config().per_app_mode) return;
  if (fg == g_hwnd) return;  // Không ghi đè chế độ khi gõ thử trong cửa sổ KeyPod
  std::wstring app = foreground_app_name(fg);
  if (app.empty()) return;
  auto it = g_app_modes.find(app);
  if (it != g_app_modes.end() && it->second != g_engine.enabled()) {
    g_engine.set_enabled(it->second);
    if (g_hwnd) PostMessageW(g_hwnd, WM_APP_SYNC_UI, 0, 0);
  }
}

void toggle_vi_mode(bool from_hook) {
  g_engine.toggle_enabled();
  if (g_engine.config().per_app_mode) {
    HWND fg = GetForegroundWindow();
    if (fg && fg != g_hwnd) {
      std::wstring app = foreground_app_name(fg);
      if (!app.empty()) g_app_modes[app] = g_engine.enabled();
    }
  }
  if (from_hook) {
    // Tránh ghi đĩa / IPC trong WH_KEYBOARD_LL để không bao giờ bị Windows gỡ hook
    if (g_hwnd) PostMessageW(g_hwnd, WM_APP_SAVE_AND_SYNC, 0, 0);
  } else {
    keypod::save_config(g_engine.config());
    update_tray();
    sync_ui_from_config();
  }
}

void send_key_result(const keypod::KeyResult& res) {
  std::vector<INPUT> inputs;
  inputs.reserve(static_cast<size_t>(res.backspace_count) * 2 + res.text.size() * 2);
  for (int i = 0; i < res.backspace_count; ++i) {
    INPUT down{};
    down.type = INPUT_KEYBOARD;
    down.ki.wVk = VK_BACK;
    down.ki.dwExtraInfo = KEYPOD_EVENT_TAG;
    INPUT up = down;
    up.ki.dwFlags = KEYEVENTF_KEYUP;
    inputs.push_back(down);
    inputs.push_back(up);
  }
  std::wstring wide = utf8_to_wide(res.text);
  for (wchar_t wc : wide) {
    INPUT down{};
    down.type = INPUT_KEYBOARD;
    down.ki.wScan = wc;
    down.ki.dwFlags = KEYEVENTF_UNICODE;
    down.ki.dwExtraInfo = KEYPOD_EVENT_TAG;
    INPUT up = down;
    up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    inputs.push_back(down);
    inputs.push_back(up);
  }
  if (!inputs.empty()) {
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
  }
}

void convert_clipboard(keypod::Charset src, keypod::Charset dst) {
  if (!OpenClipboard(g_hwnd)) return;
  HANDLE h = GetClipboardData(CF_UNICODETEXT);
  if (h) {
    const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(h));
    if (ptr) {
      std::string u8 = wide_to_utf8(ptr);
      GlobalUnlock(h);
      std::string out_u8 = keypod::Engine::convert_text(u8, src, dst);
      std::wstring out_w = utf8_to_wide(out_u8);
      HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (out_w.size() + 1) * sizeof(wchar_t));
      if (mem) {
        std::memcpy(GlobalLock(mem), out_w.c_str(), (out_w.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, mem);
      }
    }
  }
  CloseClipboard();
}

LRESULT CALLBACK low_level_mouse_proc(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION && (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN)) {
    g_engine.reset();
  }
  return CallNextHookEx(g_mouse_hook, code, wParam, lParam);
}

LRESULT CALLBACK low_level_keyboard_proc(int code, WPARAM wParam, LPARAM lParam) {
  if (code != HC_ACTION) return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
  if (kb->dwExtraInfo == KEYPOD_EVENT_TAG) {
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  bool is_down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
  bool is_up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
  bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
  bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
  bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
  bool win = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

  // Phím tắt Ctrl+Shift (nhấn rồi thả không kèm phím khác) để đổi V/E
  bool is_ctrl_vk = (kb->vkCode == VK_LCONTROL || kb->vkCode == VK_RCONTROL || kb->vkCode == VK_CONTROL);
  bool is_shift_vk = (kb->vkCode == VK_LSHIFT || kb->vkCode == VK_RSHIFT || kb->vkCode == VK_SHIFT);
  if (is_down) {
    if ((is_ctrl_vk && shift) || (is_shift_vk && ctrl)) {
      g_ctrl_shift_armed = !alt && !win;
    } else if (!is_ctrl_vk && !is_shift_vk) {
      g_ctrl_shift_armed = false;
    }
  } else if (is_up && g_ctrl_shift_armed && (is_ctrl_vk || is_shift_vk)) {
    g_ctrl_shift_armed = false;
    toggle_vi_mode(true);
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (!is_down) return CallNextHookEx(g_kbd_hook, code, wParam, lParam);

  // Phím tắt Alt+Z đổi V/E
  if (alt && !ctrl && !win && kb->vkCode == 'Z') {
    toggle_vi_mode(true);
    return 1;
  }

  sync_foreground_app();

  if (ctrl || alt || win) {
    g_engine.reset();
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (!g_engine.enabled()) {
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (kb->vkCode == VK_BACK) {
    auto res = g_engine.process_backspace();
    if (res.handled) {
      send_key_result(res);
      return 1;
    }
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (kb->vkCode == VK_ESCAPE) {
    auto res = g_engine.restore_raw();
    if (res.handled) {
      send_key_result(res);
      return 1;
    }
    g_engine.reset();
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (kb->vkCode == VK_RETURN || kb->vkCode == VK_TAB ||
      kb->vkCode == VK_LEFT || kb->vkCode == VK_RIGHT ||
      kb->vkCode == VK_UP || kb->vkCode == VK_DOWN ||
      kb->vkCode == VK_HOME || kb->vkCode == VK_END ||
      kb->vkCode == VK_DELETE) {
    auto res = g_engine.process_word_break(0);
    if (res.handled) send_key_result(res);
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  // Dịch vkCode + trạng thái Shift/CapsLock/NumLock thành ký tự ASCII (cờ 0x04 không làm đổi state bàn phím trên Win10/11)
  BYTE state[256]{};
  if (shift) state[VK_SHIFT] = 0x80;
  if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 0x01;
  if (GetKeyState(VK_NUMLOCK) & 1) state[VK_NUMLOCK] = 0x01;
  wchar_t ch_buf[4]{};
  int n = ToUnicode(kb->vkCode, kb->scanCode, state, ch_buf, 4, 0x04);
  if (n == 1 && ch_buf[0] >= 0x20 && ch_buf[0] <= 0x7E) {
    auto res = g_engine.process_char(static_cast<char>(ch_buf[0]));
    if (res.handled) {
      send_key_result(res);
      return 1;
    }
  }
  return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
}

void show_context_menu(HWND hwnd) {
  const auto& c = g_engine.config();
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING, IDM_OPEN_UI, L"Mở cửa sổ Cài đặt KeyPod…");
  SetMenuDefaultItem(menu, IDM_OPEN_UI, FALSE);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (c.enabled ? MF_CHECKED : 0), IDM_TOGGLE, L"Bật gõ Tiếng Việt (Ctrl+Shift / Alt+Z)");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (c.method == keypod::InputMethod::Telex ? MF_CHECKED : 0), IDM_TELEX, L"Kiểu gõ: Telex");
  AppendMenuW(menu, MF_STRING | (c.method == keypod::InputMethod::VNI ? MF_CHECKED : 0), IDM_VNI, L"Kiểu gõ: VNI");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (c.charset == keypod::Charset::Unicode ? MF_CHECKED : 0), IDM_UNICODE, L"Bảng mã: Unicode (dựng sẵn)");
  AppendMenuW(menu, MF_STRING | (c.charset == keypod::Charset::TCVN3 ? MF_CHECKED : 0), IDM_TCVN3, L"Bảng mã: TCVN3 (ABC)");
  AppendMenuW(menu, MF_STRING | (c.charset == keypod::Charset::VNIWindows ? MF_CHECKED : 0), IDM_VNIWIN, L"Bảng mã: VNI-Windows");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (c.modern_tone ? MF_CHECKED : 0), IDM_MODERN_TONE, L"Đặt dấu kiểu mới (oà, uý)");
  AppendMenuW(menu, MF_STRING | (c.auto_restore_english ? MF_CHECKED : 0), IDM_AUTO_RESTORE, L"Tự khôi phục từ tiếng Anh");
  AppendMenuW(menu, MF_STRING | (c.per_app_mode ? MF_CHECKED : 0), IDM_PER_APP, L"Nhớ chế độ V/E theo từng ứng dụng");
  AppendMenuW(menu, MF_STRING | (c.macro_enabled ? MF_CHECKED : 0), IDM_MACRO, L"Bật bảng gõ tắt (Macro)");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_CONV_TCVN3, L"Chuyển Clipboard: TCVN3 → Unicode");
  AppendMenuW(menu, MF_STRING, IDM_CONV_VNI, L"Chuyển Clipboard: VNI-Windows → Unicode");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING | (is_autostart_enabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"Khởi động cùng Windows");
  AppendMenuW(menu, MF_STRING, IDM_OPEN_CONFIG, L"Mở file cấu hình & bảng gõ tắt…");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Thoát KeyPod");

  POINT pt{};
  GetCursorPos(&pt);
  SetForegroundWindow(hwnd);
  TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
  PostMessageW(hwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);
}

void create_ui_controls(HWND hwnd, HINSTANCE hInst) {
  g_dpi = detect_dpi(hwnd);
  g_font_normal = CreateFontW(-MulDiv(9, static_cast<int>(g_dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_font_bold = CreateFontW(-MulDiv(9, static_cast<int>(g_dpi), 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

  auto set_font = [](HWND h, HFONT f) {
    if (h && f) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
  };

  const int pad = S(16);
  const int win_w = S(468);
  const int inner_w = win_w - pad * 2;
  int y = S(14);

  // Dòng trạng thái + nút chuyển nhanh V/E
  const int toggle_w = S(108);
  g_lbl_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                                 pad, y + S(2), inner_w - toggle_w - S(10), S(32),
                                 hwnd, ctrl_id(IDC_LBL_STATUS), hInst, nullptr);
  set_font(g_lbl_status, g_font_bold);

  g_btn_toggle_ve = CreateWindowExW(0, L"BUTTON", L"Đang bật: V", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                    pad + inner_w - toggle_w, y, toggle_w, S(28),
                                    hwnd, ctrl_id(IDC_BTN_TOGGLE_VE), hInst, nullptr);
  set_font(g_btn_toggle_ve, g_font_bold);
  y += S(38);

  // Ô gõ thử ngay
  HWND lbl_test = CreateWindowExW(0, L"STATIC", L"Gõ thử ngay:", WS_CHILD | WS_VISIBLE,
                                  pad, y + S(4), S(86), S(20), hwnd, nullptr, hInst, nullptr);
  set_font(lbl_test, g_font_normal);

  g_edit_test = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                pad + S(90), y, inner_w - S(90), S(24),
                                hwnd, ctrl_id(IDC_EDIT_TEST), hInst, nullptr);
  set_font(g_edit_test, g_font_normal);
  SendMessageW(g_edit_test, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"Thử gõ: Tieengs Vieetj (Telex) hoặc Tie6ng1 Vie6t5 (VNI)"));
  y += S(34);

  // Đường kẻ phân cách
  CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ETCHEDHORZ,
                  pad, y, inner_w, S(2), hwnd, nullptr, hInst, nullptr);
  y += S(12);

  // Kiểu gõ & Bảng mã
  HWND lbl_method = CreateWindowExW(0, L"STATIC", L"Kiểu gõ:", WS_CHILD | WS_VISIBLE,
                                    pad, y + S(4), S(86), S(20), hwnd, nullptr, hInst, nullptr);
  set_font(lbl_method, g_font_normal);
  g_cmb_method = CreateWindowExW(0, L"COMBOBOX", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                 pad + S(90), y, inner_w - S(90), S(120),
                                 hwnd, ctrl_id(IDC_CMB_METHOD), hInst, nullptr);
  set_font(g_cmb_method, g_font_normal);
  SendMessageW(g_cmb_method, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Telex"));
  SendMessageW(g_cmb_method, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"VNI"));
  y += S(32);

  HWND lbl_charset = CreateWindowExW(0, L"STATIC", L"Bảng mã:", WS_CHILD | WS_VISIBLE,
                                     pad, y + S(4), S(86), S(20), hwnd, nullptr, hInst, nullptr);
  set_font(lbl_charset, g_font_normal);
  g_cmb_charset = CreateWindowExW(0, L"COMBOBOX", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                  pad + S(90), y, inner_w - S(90), S(140),
                                  hwnd, ctrl_id(IDC_CMB_CHARSET), hInst, nullptr);
  set_font(g_cmb_charset, g_font_normal);
  SendMessageW(g_cmb_charset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Unicode (dựng sẵn — khuyên dùng)"));
  SendMessageW(g_cmb_charset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"TCVN3 (ABC / .VnTime)"));
  SendMessageW(g_cmb_charset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"VNI-Windows (VNI-Times)"));
  y += S(36);

  // Các tùy chọn checkbox
  auto add_chk = [&](CtrlId id, const wchar_t* text) -> HWND {
    HWND h = CreateWindowExW(0, L"BUTTON", text,
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                             pad, y, inner_w, S(22),
                             hwnd, ctrl_id(id), hInst, nullptr);
    set_font(h, g_font_normal);
    y += S(25);
    return h;
  };

  g_chk_enabled = add_chk(IDC_CHK_ENABLED, L"Bật gõ tiếng Việt (Ctrl+Shift hoặc Alt+Z để đổi nhanh V/E)");
  g_chk_modern = add_chk(IDC_CHK_MODERN_TONE, L"Đặt dấu kiểu mới (oà, uý thay vì òa, úy)");
  g_chk_spell = add_chk(IDC_CHK_SPELL_CHECK, L"Kiểm tra chính tả tiếng Việt");
  g_chk_restore = add_chk(IDC_CHK_AUTO_RESTORE, L"Tự động khôi phục từ tiếng Anh (windows, software…)");
  g_chk_free = add_chk(IDC_CHK_FREE_TONE, L"Cho phép bỏ dấu tự do ở cuối từ");
  g_chk_telex_w = add_chk(IDC_CHK_TELEX_W, L"Gõ 'w' độc lập thành 'ư' (Telex)");
  g_chk_per_app = add_chk(IDC_CHK_PER_APP, L"Nhớ chế độ V/E theo từng ứng dụng");
  g_chk_macro = add_chk(IDC_CHK_MACRO, L"Bật bảng gõ tắt (Macro)");
  g_chk_autostart = add_chk(IDC_CHK_AUTOSTART, L"Tự khởi động KeyPod cùng Windows");

  y += S(6);
  const wchar_t* admin_note = g_is_elevated
      ? L"Quyền hiện tại: Administrator — gõ được tiếng Việt trong mọi ứng dụng."
      : L"Mẹo: Nếu gõ trong ứng dụng chạy quyền Admin không ăn, hãy chạy KeyPod bằng Run as administrator.";
  HWND lbl_note = CreateWindowExW(0, L"STATIC", admin_note, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                  pad, y, inner_w, S(34),
                                  hwnd, ctrl_id(IDC_LBL_ADMIN_NOTE), hInst, nullptr);
  set_font(lbl_note, g_font_normal);
  y += S(40);

  // Thanh nút bấm đáy cửa sổ
  HWND btn_cfg = CreateWindowExW(0, L"BUTTON", L"Mở file cấu hình / Macro…",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                 pad, y, S(178), S(30),
                                 hwnd, ctrl_id(IDC_BTN_OPEN_CONFIG), hInst, nullptr);
  set_font(btn_cfg, g_font_normal);

  HWND btn_exit = CreateWindowExW(0, L"BUTTON", L"Thoát",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  pad + inner_w - S(82), y, S(82), S(30),
                                  hwnd, ctrl_id(IDC_BTN_EXIT), hInst, nullptr);
  set_font(btn_exit, g_font_normal);

  HWND btn_hide = CreateWindowExW(0, L"BUTTON", L"Ẩn xuống khay",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  pad + inner_w - S(82) - S(8) - S(124), y, S(124), S(30),
                                  hwnd, ctrl_id(IDC_BTN_HIDE_TRAY), hInst, nullptr);
  set_font(btn_hide, g_font_normal);

  y += S(44);

  // Căn kích thước cửa sổ vừa khít nội dung và đặt giữa màn hình
  RECT rc{0, 0, win_w, y};
  DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
  DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
  AdjustWindowRectEx(&rc, style, FALSE, ex_style);
  int fw = rc.right - rc.left;
  int fh = rc.bottom - rc.top;
  int sx = GetSystemMetrics(SM_CXSCREEN);
  int sy = GetSystemMetrics(SM_CYSCREEN);
  SetWindowPos(hwnd, nullptr, (sx - fw) / 2, (sy - fh) / 2, fw, fh, SWP_NOZORDER);
}

void apply_ui_changes() {
  if (g_syncing_ui) return;
  auto cfg = g_engine.config();
  auto is_chk = [](HWND h) {
    return h && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
  };

  cfg.enabled = is_chk(g_chk_enabled);
  int m_idx = static_cast<int>(SendMessageW(g_cmb_method, CB_GETCURSEL, 0, 0));
  cfg.method = (m_idx == 1) ? keypod::InputMethod::VNI : keypod::InputMethod::Telex;
  int cs_idx = static_cast<int>(SendMessageW(g_cmb_charset, CB_GETCURSEL, 0, 0));
  if (cs_idx == 1) cfg.charset = keypod::Charset::TCVN3;
  else if (cs_idx == 2) cfg.charset = keypod::Charset::VNIWindows;
  else cfg.charset = keypod::Charset::Unicode;

  cfg.modern_tone = is_chk(g_chk_modern);
  cfg.spell_check = is_chk(g_chk_spell);
  cfg.auto_restore_english = is_chk(g_chk_restore);
  cfg.free_tone = is_chk(g_chk_free);
  cfg.telex_w_as_u_horn = is_chk(g_chk_telex_w);
  cfg.per_app_mode = is_chk(g_chk_per_app);
  cfg.macro_enabled = is_chk(g_chk_macro);

  bool want_autostart = is_chk(g_chk_autostart);
  if (want_autostart != is_autostart_enabled()) {
    set_autostart(want_autostart);
  }
  cfg.auto_start = want_autostart;

  g_engine.set_config(cfg);
  keypod::save_config(cfg);
  update_tray();
  sync_ui_from_config();
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (g_msg_taskbar_created != 0 && msg == g_msg_taskbar_created) {
    g_tray_added = false;
    g_tray_retries = 0;
    add_tray_icon(false);
    return 0;
  }
  if (g_msg_show_window != 0 && msg == g_msg_show_window) {
    show_main_window();
    return 0;
  }

  switch (msg) {
    case WM_TIMER:
      if (wParam == IDT_TRAY_RETRY) {
        ++g_tray_retries;
        if (add_tray_icon(false) || g_tray_retries >= 15) {
          KillTimer(hwnd, IDT_TRAY_RETRY);
        }
      }
      return 0;

    case WM_APP_SYNC_UI:
      update_tray();
      sync_ui_from_config();
      return 0;

    case WM_APP_SAVE_AND_SYNC:
      keypod::save_config(g_engine.config());
      update_tray();
      sync_ui_from_config();
      return 0;

    case WM_TRAY:
      if (lParam == WM_LBUTTONUP) {
        toggle_vi_mode(false);
      } else if (lParam == WM_LBUTTONDBLCLK) {
        show_main_window();
      } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
        show_context_menu(hwnd);
      }
      return 0;

    case WM_SIZE:
      if (wParam == SIZE_MINIMIZED && g_tray_added) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_CLOSE:
      if (g_tray_added) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      // Nếu vì lý do nào đó tray không gắn được, thu nhỏ xuống Taskbar để người dùng không bị mất cửa sổ
      ShowWindow(hwnd, SW_MINIMIZE);
      return 0;

    case WM_COMMAND: {
      UINT id = LOWORD(wParam);
      UINT code = HIWORD(wParam);

      // Sự kiện từ cửa sổ Cài đặt
      if (id == IDC_BTN_TOGGLE_VE && code == BN_CLICKED) {
        toggle_vi_mode(false);
        return 0;
      }
      if (id == IDC_BTN_HIDE_TRAY && code == BN_CLICKED) {
        if (g_tray_added) ShowWindow(hwnd, SW_HIDE);
        else ShowWindow(hwnd, SW_MINIMIZE);
        return 0;
      }
      if (id == IDC_BTN_EXIT && code == BN_CLICKED) {
        DestroyWindow(hwnd);
        return 0;
      }
      if (id == IDC_BTN_OPEN_CONFIG && code == BN_CLICKED) {
        keypod::save_config(g_engine.config());
        std::wstring p = utf8_to_wide(keypod::default_config_path());
        ShellExecuteW(hwnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if ((id == IDC_CMB_METHOD || id == IDC_CMB_CHARSET) && code == CBN_SELCHANGE) {
        apply_ui_changes();
        return 0;
      }
      if (id >= IDC_CHK_ENABLED && id <= IDC_CHK_AUTOSTART && code == BN_CLICKED) {
        apply_ui_changes();
        return 0;
      }

      // Sự kiện từ menu chuột phải khay hệ thống
      auto cfg = g_engine.config();
      switch (id) {
        case IDM_OPEN_UI:
          show_main_window();
          return 0;
        case IDM_TOGGLE:
          toggle_vi_mode(false);
          return 0;
        case IDM_TELEX: cfg.method = keypod::InputMethod::Telex; break;
        case IDM_VNI: cfg.method = keypod::InputMethod::VNI; break;
        case IDM_UNICODE: cfg.charset = keypod::Charset::Unicode; break;
        case IDM_TCVN3: cfg.charset = keypod::Charset::TCVN3; break;
        case IDM_VNIWIN: cfg.charset = keypod::Charset::VNIWindows; break;
        case IDM_MODERN_TONE: cfg.modern_tone = !cfg.modern_tone; break;
        case IDM_AUTO_RESTORE: cfg.auto_restore_english = !cfg.auto_restore_english; break;
        case IDM_PER_APP: cfg.per_app_mode = !cfg.per_app_mode; break;
        case IDM_MACRO: cfg.macro_enabled = !cfg.macro_enabled; break;
        case IDM_CONV_TCVN3: convert_clipboard(keypod::Charset::TCVN3, keypod::Charset::Unicode); return 0;
        case IDM_CONV_VNI: convert_clipboard(keypod::Charset::VNIWindows, keypod::Charset::Unicode); return 0;
        case IDM_AUTOSTART: {
          bool next = !is_autostart_enabled();
          set_autostart(next);
          cfg.auto_start = next;
          break;
        }
        case IDM_OPEN_CONFIG: {
          keypod::save_config(cfg);
          std::wstring p = utf8_to_wide(keypod::default_config_path());
          ShellExecuteW(hwnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          return 0;
        }
        case IDM_EXIT:
          DestroyWindow(hwnd);
          return 0;
        default:
          return DefWindowProcW(hwnd, msg, wParam, lParam);
      }
      g_engine.set_config(cfg);
      keypod::save_config(cfg);
      update_tray();
      sync_ui_from_config();
      return 0;
    }

    case WM_DESTROY:
      KillTimer(hwnd, IDT_TRAY_RETRY);
      if (g_tray_added) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_tray_added = false;
      }
      PostQuitMessage(0);
      return 0;

    default:
      return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

bool cmdline_has_background_flag(PWSTR cmdline) {
  if (!cmdline || !*cmdline) return false;
  std::wstring s(cmdline);
  for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
  return s.find(L"--background") != std::wstring::npos ||
         s.find(L"--minimized") != std::wstring::npos ||
         s.find(L"/background") != std::wstring::npos;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int) {
  g_msg_show_window = RegisterWindowMessageW(L"KeyPodShowWindowMsg");
  g_msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"KeyPodSingleInstanceMutex");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (mutex) CloseHandle(mutex);
    if (!cmdline_has_background_flag(lpCmdLine)) {
      if (HWND existing = FindWindowW(MAIN_WND_CLASS, nullptr)) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(existing, g_msg_show_window, 0, 0);
      }
    }
    return 0;
  }

  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
  InitCommonControlsEx(&icc);

  g_is_elevated = check_is_elevated();

  auto cfg = keypod::load_config();
  g_engine.set_config(cfg);
  if (cfg.auto_start && !is_autostart_enabled()) {
    set_autostart(true);
  }
  keypod::save_config(cfg);

  g_icon_vi = create_badge_icon(L'V', RGB(220, 38, 38));
  g_icon_en = create_badge_icon(L'E', RGB(37, 99, 235));

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_BTNFACE + 1));
  wc.hIcon = g_icon_vi;
  wc.hIconSm = g_icon_vi;
  wc.lpszClassName = MAIN_WND_CLASS;
  RegisterClassExW(&wc);

  DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
  g_hwnd = CreateWindowExW(0, MAIN_WND_CLASS, L"KeyPod — Bộ gõ tiếng Việt (MIT)", style,
                           CW_USEDEFAULT, CW_USEDEFAULT, 480, 480,
                           nullptr, nullptr, hInst, nullptr);

  // Cho phép Explorer (Medium) và instance thứ 2 gửi message vào KeyPod ngay cả khi chạy quyền Admin
  allow_uipi_message(g_hwnd, WM_TRAY);
  allow_uipi_message(g_hwnd, g_msg_taskbar_created);
  allow_uipi_message(g_hwnd, g_msg_show_window);

  create_ui_controls(g_hwnd, hInst);

  g_kbd_hook = SetWindowsHookExW(WH_KEYBOARD_LL, low_level_keyboard_proc, hInst, 0);
  g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, low_level_mouse_proc, hInst, 0);

  bool start_bg = cmdline_has_background_flag(lpCmdLine);
  HICON cur_icon = g_engine.enabled() ? g_icon_vi : g_icon_en;
  SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(cur_icon));
  SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(cur_icon));
  add_tray_icon(start_bg);
  sync_ui_from_config();

  if (!start_bg || !g_tray_added) {
    show_main_window();
  }

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (!IsWindowVisible(g_hwnd) || !IsDialogMessageW(g_hwnd, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }

  if (g_mouse_hook) UnhookWindowsHookEx(g_mouse_hook);
  if (g_kbd_hook) UnhookWindowsHookEx(g_kbd_hook);
  if (g_font_normal) DeleteObject(g_font_normal);
  if (g_font_bold) DeleteObject(g_font_bold);
  if (g_icon_vi) DestroyIcon(g_icon_vi);
  if (g_icon_en) DestroyIcon(g_icon_en);
  if (mutex) CloseHandle(mutex);
  return 0;
}
