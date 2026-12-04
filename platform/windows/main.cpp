// KeyPod cho Windows — Native Win32 (0 phụ thuộc ngoài, chạy Portable .exe hoặc tự khởi động cùng Windows)
// Giấy phép: MIT License
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "keypod_core.hpp"

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr ULONG_PTR KEYPOD_EVENT_TAG = 0x4B504F44; // "KPOD"

enum MenuId : UINT {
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

HWND g_hwnd = nullptr;
HHOOK g_kbd_hook = nullptr;
HICON g_icon_vi = nullptr;
HICON g_icon_en = nullptr;
NOTIFYICONDATAW g_nid{};

keypod::Engine g_engine;
HWND g_last_fg = nullptr;
std::unordered_map<std::wstring, bool> g_app_modes;
bool g_ctrl_shift_armed = false;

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

// Tạo icon 32x32 chữ V (đỏ) hoặc E (xanh) trực tiếp bằng GDI (không cần file .ico ngoài)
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
  HBITMAP mask_bmp = CreateBitmap(sz, sz, 1, 1, nullptr);
  HGDIOBJ old_bmp = SelectObject(mem, color_bmp);

  HBRUSH brush = CreateSolidBrush(bg_color);
  HPEN pen = CreatePen(PS_SOLID, 1, bg_color);
  HGDIOBJ old_brush = SelectObject(mem, brush);
  HGDIOBJ old_pen = SelectObject(mem, pen);
  RoundRect(mem, 1, 1, sz - 1, sz - 1, 8, 8);

  HFONT font = CreateFontW(22, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  HGDIOBJ old_font = SelectObject(mem, font);
  SetBkMode(mem, TRANSPARENT);
  SetTextColor(mem, RGB(255, 255, 255));
  RECT rc{0, 0, sz, sz};
  wchar_t txt[2] = {letter, 0};
  DrawTextW(mem, txt, 1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

  // Đảm bảo kênh alpha đặc cho vùng vẽ
  if (bits) {
    auto* px = static_cast<uint32_t*>(bits);
    for (int i = 0; i < sz * sz; ++i) {
      if ((px[i] & 0x00FFFFFF) != 0) px[i] |= 0xFF000000;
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
    std::wstring cmd = std::wstring(L"\"") + exe + L"\"";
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

void update_tray() {
  bool vi = g_engine.enabled();
  g_nid.hIcon = vi ? g_icon_vi : g_icon_en;
  const wchar_t* method = (g_engine.config().method == keypod::InputMethod::VNI) ? L"VNI" : L"Telex";
  swprintf_s(g_nid.szTip, L"KeyPod — %s (%s)", vi ? L"Tiếng Việt" : L"Tiếng Anh", method);
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void sync_foreground_app() {
  HWND fg = GetForegroundWindow();
  if (fg == g_last_fg) return;
  g_last_fg = fg;
  g_engine.reset();
  if (!g_engine.config().per_app_mode) return;
  std::wstring app = foreground_app_name(fg);
  if (app.empty()) return;
  auto it = g_app_modes.find(app);
  if (it != g_app_modes.end() && it->second != g_engine.enabled()) {
    g_engine.set_enabled(it->second);
    update_tray();
  }
}

void toggle_vi_mode() {
  g_engine.toggle_enabled();
  if (g_engine.config().per_app_mode) {
    std::wstring app = foreground_app_name(GetForegroundWindow());
    if (!app.empty()) g_app_modes[app] = g_engine.enabled();
  }
  keypod::save_config(g_engine.config());
  update_tray();
}

void send_key_result(const keypod::KeyResult& res) {
  std::vector<INPUT> inputs;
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
        memcpy(GlobalLock(mem), out_w.c_str(), (out_w.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(mem);
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, mem);
      }
    }
  }
  CloseClipboard();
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
    toggle_vi_mode();
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  if (!is_down) return CallNextHookEx(g_kbd_hook, code, wParam, lParam);

  // Phím tắt Alt+Z đổi V/E
  if (alt && !ctrl && !win && kb->vkCode == 'Z') {
    toggle_vi_mode();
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
      kb->vkCode == VK_HOME || kb->vkCode == VK_END) {
    auto res = g_engine.process_word_break(0);
    if (res.handled) send_key_result(res);
    return CallNextHookEx(g_kbd_hook, code, wParam, lParam);
  }

  // Dịch vkCode + trạng thái Shift/CapsLock thành ký tự ASCII
  BYTE state[256]{};
  if (shift) state[VK_SHIFT] = 0x80;
  if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 0x01;
  wchar_t ch_buf[4]{};
  int n = ToUnicode(kb->vkCode, kb->scanCode, state, ch_buf, 4, 0);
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
  DestroyMenu(menu);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_TRAY:
      if (lParam == WM_LBUTTONUP) toggle_vi_mode();
      else if (lParam == WM_RBUTTONUP) show_context_menu(hwnd);
      return 0;
    case WM_COMMAND: {
      auto cfg = g_engine.config();
      switch (LOWORD(wParam)) {
        case IDM_TOGGLE: toggle_vi_mode(); return 0;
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
        default: return 0;
      }
      g_engine.set_config(cfg);
      keypod::save_config(cfg);
      update_tray();
      return 0;
    }
    case WM_DESTROY:
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"KeyPodSingleInstanceMutex");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    if (mutex) CloseHandle(mutex);
    return 0;
  }

  auto cfg = keypod::load_config();
  g_engine.set_config(cfg);
  // Đồng bộ thiết lập tự khởi động lần đầu nếu file config bật auto_start
  if (cfg.auto_start && !is_autostart_enabled()) {
    set_autostart(true);
  }
  keypod::save_config(cfg);

  g_icon_vi = create_badge_icon(L'V', RGB(220, 38, 38));
  g_icon_en = create_badge_icon(L'E', RGB(37, 99, 235));

  WNDCLASSW wc{};
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = hInst;
  wc.lpszClassName = L"KeyPodTrayClass";
  RegisterClassW(&wc);

  g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"KeyPod", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, nullptr);

  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_hwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_INFO;
  g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = g_engine.enabled() ? g_icon_vi : g_icon_en;
  wcscpy_s(g_nid.szTip, L"KeyPod — Bộ gõ tiếng Việt");
  wcscpy_s(g_nid.szInfoTitle, L"KeyPod đang chạy");
  wcscpy_s(g_nid.szInfo, L"Bấm chuột trái để đổi V/E (hoặc Ctrl+Shift / Alt+Z). Chuột phải để mở cài đặt.");
  g_nid.dwInfoFlags = NIIF_INFO;
  Shell_NotifyIconW(NIM_ADD, &g_nid);
  g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  update_tray();

  g_kbd_hook = SetWindowsHookExW(WH_KEYBOARD_LL, low_level_keyboard_proc, hInst, 0);

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  if (g_kbd_hook) UnhookWindowsHookEx(g_kbd_hook);
  if (g_icon_vi) DestroyIcon(g_icon_vi);
  if (g_icon_en) DestroyIcon(g_icon_en);
  if (mutex) CloseHandle(mutex);
  return 0;
}
