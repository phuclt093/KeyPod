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
#include <winhttp.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "keypod_core.hpp"

#ifndef KEYPOD_VERSION_STR
#define KEYPOD_VERSION_STR "1.0.18"
#endif

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_APP_SYNC_UI = WM_APP + 2;
constexpr UINT WM_APP_SAVE_AND_SYNC = WM_APP + 3;
constexpr UINT WM_APP_UPDATE_CHECKED = WM_APP + 4;
constexpr UINT WM_APP_UPDATE_DOWNLOADED = WM_APP + 5;
constexpr UINT_PTR IDT_TRAY_RETRY = 1;
constexpr UINT_PTR IDT_UPDATE_CHECK = 2;
constexpr ULONG_PTR KEYPOD_EVENT_TAG = 0x4B504F44;  // "KPOD"
constexpr wchar_t MAIN_WND_CLASS[] = L"KeyPodMainClass";
constexpr wchar_t KEYPOD_DOWNLOAD_URL[] = L"https://keypod.pages.dev/download.html";
constexpr wchar_t KEYPOD_FALLBACK_UPDATE_URL[] = L"https://keypod.pages.dev/update.json";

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
  IDM_CHECK_UPDATE,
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
  IDC_BTN_CHECK_UPDATE,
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
HWND g_btn_check_update = nullptr;
std::atomic<bool> g_update_busy{false};
std::wstring g_available_update_ver;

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

// ---- Trình tự kiểm tra & tự cập nhật qua WinHTTP (0 phụ thuộc ngoài) ----
struct UpdateCheckResult {
  bool interactive = false;
  bool ok = false;
  bool update_available = false;
  bool is_setup_installer = true;
  std::string latest_version;
  std::string download_url;
  std::string release_url;
  std::wstring error_msg;
};

struct UpdateDownloadResult {
  bool ok = false;
  bool is_setup_installer = true;
  std::wstring file_path;
  std::wstring error_msg;
};

struct SemVer {
  int major = 0;
  int minor = 0;
  int patch = 0;
};

SemVer parse_semver(const std::string& raw) {
  SemVer v{};
  size_t i = 0;
  while (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V' || raw[i] == ' ')) ++i;
  int nums[3] = {0, 0, 0};
  int part = 0;
  while (i < raw.size() && part < 3) {
    if (std::isdigit(static_cast<unsigned char>(raw[i]))) {
      nums[part] = nums[part] * 10 + (raw[i] - '0');
    } else if (raw[i] == '.') {
      ++part;
    } else {
      break;
    }
    ++i;
  }
  v.major = nums[0];
  v.minor = nums[1];
  v.patch = nums[2];
  return v;
}

int compare_semver_str(const std::string& a, const std::string& b) {
  SemVer va = parse_semver(a);
  SemVer vb = parse_semver(b);
  if (va.major != vb.major) return va.major > vb.major ? 1 : -1;
  if (va.minor != vb.minor) return va.minor > vb.minor ? 1 : -1;
  if (va.patch != vb.patch) return va.patch > vb.patch ? 1 : -1;
  return 0;
}

std::string json_extract_string(const std::string& json, const std::string& key, size_t start_pos = 0, size_t* next_pos = nullptr) {
  std::string pat = "\"" + key + "\"";
  size_t pos = json.find(pat, start_pos);
  if (pos == std::string::npos) return {};
  pos = json.find(':', pos + pat.size());
  if (pos == std::string::npos) return {};
  pos = json.find('"', pos + 1);
  if (pos == std::string::npos) return {};
  ++pos;
  std::string out;
  while (pos < json.size()) {
    char c = json[pos++];
    if (c == '\\' && pos < json.size()) {
      char n = json[pos++];
      if (n == '"' || n == '\\' || n == '/') out.push_back(n);
      else if (n == 'n') out.push_back('\n');
      else if (n == 'r') out.push_back('\r');
      else if (n == 't') out.push_back('\t');
      else out.push_back(n);
    } else if (c == '"') {
      if (next_pos) *next_pos = pos;
      return out;
    } else {
      out.push_back(c);
    }
  }
  return {};
}

std::string to_lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool winhttp_fetch(const std::wstring& url, std::string* out_body, const std::wstring* save_file_path, std::wstring& out_err) {
  URL_COMPONENTSW uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256]{};
  wchar_t path[2048]{};
  wchar_t extra[2048]{};
  uc.lpszHostName = host;
  uc.dwHostNameLength = ARRAYSIZE(host);
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = ARRAYSIZE(path);
  uc.lpszExtraInfo = extra;
  uc.dwExtraInfoLength = ARRAYSIZE(extra);
  if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
    out_err = L"URL cập nhật không hợp lệ.";
    return false;
  }
  std::wstring full_path = std::wstring(uc.lpszUrlPath) + std::wstring(uc.lpszExtraInfo);

  std::wstring ua = L"KeyPod/" + utf8_to_wide(KEYPOD_VERSION_STR);
  HINTERNET hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) {
    hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (!hSession) {
    out_err = L"Không khởi tạo được kết nối mạng (WinHTTP).";
    return false;
  }

  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));
  WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 60000);

  HINTERNET hConnect = WinHttpConnect(hSession, uc.lpszHostName, uc.nPort, 0);
  if (!hConnect) {
    WinHttpCloseHandle(hSession);
    out_err = L"Không kết nối được tới máy chủ GitHub.";
    return false;
  }

  DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", full_path.c_str(), nullptr,
                                          WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!hRequest) {
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    out_err = L"Không tạo được yêu cầu HTTP.";
    return false;
  }

  const wchar_t* headers = save_file_path ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Accept: application/vnd.github+json\r\n";
  DWORD headers_len = save_file_path ? 0 : static_cast<DWORD>(-1);
  bool ok = false;
  if (WinHttpSendRequest(hRequest, headers, headers_len, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      WinHttpReceiveResponse(hRequest, nullptr)) {
    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    if (status >= 200 && status < 300) {
      HANDLE hFile = INVALID_HANDLE_VALUE;
      if (save_file_path) {
        hFile = CreateFileW(save_file_path->c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
          out_err = L"Không tạo được tệp tạm để lưu bản cập nhật.";
        }
      }
      if (!save_file_path || hFile != INVALID_HANDLE_VALUE) {
        std::vector<char> buf(65536);
        DWORD total_written = 0;
        ok = true;
        for (;;) {
          DWORD avail = 0;
          if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            ok = false;
            out_err = L"Mất kết nối trong lúc tải dữ liệu.";
            break;
          }
          if (avail == 0) break;
          DWORD to_read = avail < buf.size() ? avail : static_cast<DWORD>(buf.size());
          DWORD read_bytes = 0;
          if (!WinHttpReadData(hRequest, buf.data(), to_read, &read_bytes) || read_bytes == 0) break;
          if (out_body) {
            out_body->append(buf.data(), read_bytes);
          }
          if (hFile != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            if (!WriteFile(hFile, buf.data(), read_bytes, &written, nullptr) || written != read_bytes) {
              ok = false;
              out_err = L"Lỗi ghi tệp cài đặt xuống ổ đĩa.";
              break;
            }
            total_written += written;
          }
        }
        if (hFile != INVALID_HANDLE_VALUE) {
          CloseHandle(hFile);
          if (!ok || total_written == 0) {
            DeleteFileW(save_file_path->c_str());
            if (ok) {
              ok = false;
              out_err = L"Tệp cập nhật tải về rỗng.";
            }
          }
        }
      }
    } else {
      wchar_t msg[96]{};
      swprintf_s(msg, L"Máy chủ trả về mã lỗi HTTP %lu.", status);
      out_err = msg;
    }
  } else {
    out_err = L"Không thể kết nối Internet hoặc máy chủ cập nhật.";
  }

  WinHttpCloseHandle(hRequest);
  WinHttpCloseHandle(hConnect);
  WinHttpCloseHandle(hSession);
  return ok;
}

bool should_auto_check_update_today() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\KeyPod", 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return true;
  }
  DWORD last_ts = 0;
  DWORD sz = sizeof(last_ts);
  LONG r = RegQueryValueExW(key, L"LastUpdateCheck", nullptr, nullptr, reinterpret_cast<BYTE*>(&last_ts), &sz);
  RegCloseKey(key);
  if (r != ERROR_SUCCESS) return true;
  std::time_t now = std::time(nullptr);
  return (now - static_cast<std::time_t>(last_ts)) >= 24 * 60 * 60;
}

void save_last_update_check_now() {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\KeyPod", 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
    DWORD now_ts = static_cast<DWORD>(std::time(nullptr));
    RegSetValueExW(key, L"LastUpdateCheck", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&now_ts), sizeof(now_ts));
    RegCloseKey(key);
  }
}

void start_check_update_async(bool interactive) {
  if (g_update_busy.exchange(true)) return;
  if (interactive && g_btn_check_update) {
    SetWindowTextW(g_btn_check_update, L"Đang kiểm tra…");
    EnableWindow(g_btn_check_update, FALSE);
  }
  HWND target = g_hwnd;
  std::thread([interactive, target]() {
    auto* res = new UpdateCheckResult();
    res->interactive = interactive;
    std::string body;
    std::wstring err;
    bool fetched = winhttp_fetch(L"https://api.github.com/repos/phuclt093/KeyPod/releases/latest", &body, nullptr, err);
    if (!fetched || json_extract_string(body, "tag_name").empty()) {
      std::string fb_body;
      std::wstring fb_err;
      if (winhttp_fetch(KEYPOD_FALLBACK_UPDATE_URL, &fb_body, nullptr, fb_err) && !fb_body.empty()) {
        body = std::move(fb_body);
        fetched = true;
      }
    }
    if (fetched) {
      std::string tag = json_extract_string(body, "tag_name");
      if (tag.empty()) tag = json_extract_string(body, "version");
      std::string html_url = json_extract_string(body, "html_url");
      if (!tag.empty()) {
        std::string ver = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
        res->ok = true;
        res->latest_version = ver;
        res->release_url = html_url.empty() ? "https://keypod.pages.dev/download.html" : html_url;
        res->update_available = compare_semver_str(ver, KEYPOD_VERSION_STR) > 0;

        // Quét danh sách asset để chọn KeyPod-Setup-*.exe (fallback KeyPod-Portable-*.exe)
        std::string setup_url;
        std::string portable_url;
        std::string any_exe_url;
        size_t pos = 0;
        while (pos < body.size()) {
          size_t next = pos;
          std::string dl = json_extract_string(body, "browser_download_url", pos, &next);
          if (dl.empty() || next <= pos) break;
          pos = next;
          std::string low = to_lower_ascii(dl);
          if (low.size() >= 4 && low.compare(low.size() - 4, 4, ".exe") == 0) {
            if (low.find("setup") != std::string::npos) setup_url = dl;
            else if (low.find("portable") != std::string::npos) portable_url = dl;
            else if (any_exe_url.empty()) any_exe_url = dl;
          }
        }
        if (!setup_url.empty()) {
          res->download_url = setup_url;
          res->is_setup_installer = true;
        } else if (!portable_url.empty()) {
          res->download_url = portable_url;
          res->is_setup_installer = false;
        } else if (!any_exe_url.empty()) {
          res->download_url = any_exe_url;
          res->is_setup_installer = true;
        }
        save_last_update_check_now();
      } else {
        res->error_msg = L"Không đọc được thông tin phiên bản từ GitHub.";
      }
    } else {
      res->error_msg = err;
    }
    if (!target || !PostMessageW(target, WM_APP_UPDATE_CHECKED, 0, reinterpret_cast<LPARAM>(res))) {
      delete res;
      g_update_busy = false;
    }
  }).detach();
}

void start_download_update_async(const std::string& latest_ver, const std::string& url, bool is_setup) {
  if (g_update_busy.exchange(true)) return;
  if (g_btn_check_update) {
    SetWindowTextW(g_btn_check_update, L"Đang tải…");
    EnableWindow(g_btn_check_update, FALSE);
  }
  HWND target = g_hwnd;
  std::thread([latest_ver, url, is_setup, target]() {
    auto* res = new UpdateDownloadResult();
    res->is_setup_installer = is_setup;
    wchar_t tmp_dir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp_dir);
    std::wstring fname = (is_setup ? L"KeyPod-Setup-" : L"KeyPod-Portable-") + utf8_to_wide(latest_ver) + L".exe";
    std::wstring dest = std::wstring(tmp_dir) + fname;
    std::wstring err;
    if (winhttp_fetch(utf8_to_wide(url), nullptr, &dest, err)) {
      res->ok = true;
      res->file_path = dest;
    } else {
      res->ok = false;
      res->error_msg = err;
    }
    if (!target || !PostMessageW(target, WM_APP_UPDATE_DOWNLOADED, 0, reinterpret_cast<LPARAM>(res))) {
      delete res;
      g_update_busy = false;
    }
  }).detach();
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
  if (code == HC_ACTION && (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN ||
                            wParam == WM_MBUTTONDOWN || wParam == WM_XBUTTONDOWN)) {
    g_ctrl_shift_armed = false;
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

  static bool z_down = false;
  const bool repeat_z = kb->vkCode == 'Z' && z_down;
  if (kb->vkCode == 'Z') z_down = is_down;
  if (!is_down) return CallNextHookEx(g_kbd_hook, code, wParam, lParam);

  // Phím tắt Alt+Z đổi V/E
  if (alt && !ctrl && !win && kb->vkCode == 'Z') {
    if (!repeat_z) toggle_vi_mode(true);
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
  std::wstring upd_label = g_available_update_ver.empty()
      ? (L"Kiểm tra cập nhật… (v" + utf8_to_wide(KEYPOD_VERSION_STR) + L")")
      : (L"Cập nhật KeyPod v" + g_available_update_ver + L"…");
  AppendMenuW(menu, MF_STRING, IDM_CHECK_UPDATE, upd_label.c_str());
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
  HWND btn_cfg = CreateWindowExW(0, L"BUTTON", L"Cấu hình / Macro…",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                 pad, y, S(132), S(30),
                                 hwnd, ctrl_id(IDC_BTN_OPEN_CONFIG), hInst, nullptr);
  set_font(btn_cfg, g_font_normal);

  g_btn_check_update = CreateWindowExW(0, L"BUTTON", L"Cập nhật…",
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                       pad + S(138), y, S(96), S(30),
                                       hwnd, ctrl_id(IDC_BTN_CHECK_UPDATE), hInst, nullptr);
  set_font(g_btn_check_update, g_font_normal);

  HWND btn_exit = CreateWindowExW(0, L"BUTTON", L"Thoát",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  pad + inner_w - S(72), y, S(72), S(30),
                                  hwnd, ctrl_id(IDC_BTN_EXIT), hInst, nullptr);
  set_font(btn_exit, g_font_normal);

  HWND btn_hide = CreateWindowExW(0, L"BUTTON", L"Ẩn xuống khay",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  pad + inner_w - S(72) - S(6) - S(116), y, S(116), S(30),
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
      } else if (wParam == IDT_UPDATE_CHECK) {
        KillTimer(hwnd, IDT_UPDATE_CHECK);
        if (should_auto_check_update_today()) {
          start_check_update_async(false);
        }
      }
      return 0;

    case WM_APP_UPDATE_CHECKED: {
      auto* res = reinterpret_cast<UpdateCheckResult*>(lParam);
      g_update_busy = false;
      if (g_btn_check_update) {
        SetWindowTextW(g_btn_check_update, L"Cập nhật…");
        EnableWindow(g_btn_check_update, TRUE);
      }
      if (res) {
        if (!res->ok) {
          if (res->interactive) {
            std::wstring msg = res->error_msg + L"\n\nBạn có muốn mở trang tải KeyPod trên trình duyệt không?";
            if (MessageBoxW(hwnd, msg.c_str(), L"Không kiểm tra được cập nhật", MB_YESNO | MB_ICONWARNING) == IDYES) {
              ShellExecuteW(hwnd, L"open", KEYPOD_DOWNLOAD_URL, nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
        } else if (!res->update_available) {
          if (res->interactive) {
            std::wstring msg = L"KeyPod đã là phiên bản mới nhất (v" + utf8_to_wide(KEYPOD_VERSION_STR) + L").";
            MessageBoxW(hwnd, msg.c_str(), L"Kiểm tra cập nhật KeyPod", MB_OK | MB_ICONINFORMATION);
          }
        } else {
          g_available_update_ver = utf8_to_wide(res->latest_version);
          if (g_btn_check_update) {
            std::wstring lbl = L"Cập nhật v" + g_available_update_ver;
            SetWindowTextW(g_btn_check_update, lbl.c_str());
          }
          std::wstring msg = L"Đã có bản KeyPod v" + g_available_update_ver +
                             L" (bản hiện tại: v" + utf8_to_wide(KEYPOD_VERSION_STR) +
                             L").\n\nBạn có muốn tải và tự động cập nhật ngay bây giờ không?";
          if (MessageBoxW(hwnd, msg.c_str(), L"Có bản cập nhật KeyPod mới", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
            if (!res->download_url.empty()) {
              start_download_update_async(res->latest_version, res->download_url, res->is_setup_installer);
            } else {
              std::wstring u = utf8_to_wide(res->release_url);
              ShellExecuteW(hwnd, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
        }
        delete res;
      }
      return 0;
    }

    case WM_APP_UPDATE_DOWNLOADED: {
      auto* res = reinterpret_cast<UpdateDownloadResult*>(lParam);
      g_update_busy = false;
      if (g_btn_check_update) {
        SetWindowTextW(g_btn_check_update, L"Cập nhật…");
        EnableWindow(g_btn_check_update, TRUE);
      }
      if (res) {
        if (res->ok && !res->file_path.empty()) {
          const wchar_t* params = res->is_setup_installer
              ? L"/SILENT /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS"
              : nullptr;
          HINSTANCE h = ShellExecuteW(nullptr, L"open", res->file_path.c_str(), params, nullptr, SW_SHOWNORMAL);
          if (reinterpret_cast<INT_PTR>(h) > 32) {
            delete res;
            DestroyWindow(hwnd);
            return 0;
          }
          MessageBoxW(hwnd, L"Đã tải bản cài đặt nhưng không tự khởi chạy được. Hãy mở trang tải để cài thủ công.",
                      L"Cập nhật KeyPod", MB_OK | MB_ICONWARNING);
        } else {
          std::wstring msg = L"Tải bản cập nhật thất bại: " + res->error_msg +
                             L"\n\nBạn có muốn mở trang tải KeyPod không?";
          if (MessageBoxW(hwnd, msg.c_str(), L"Tải cập nhật thất bại", MB_YESNO | MB_ICONWARNING) == IDYES) {
            ShellExecuteW(hwnd, L"open", KEYPOD_DOWNLOAD_URL, nullptr, nullptr, SW_SHOWNORMAL);
          }
        }
        delete res;
      }
      return 0;
    }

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
      if (id == IDC_BTN_CHECK_UPDATE && code == BN_CLICKED) {
        start_check_update_async(true);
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
        case IDM_CHECK_UPDATE:
          start_check_update_async(true);
          return 0;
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
      KillTimer(hwnd, IDT_UPDATE_CHECK);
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
  std::wstring win_title = L"KeyPod v" + utf8_to_wide(KEYPOD_VERSION_STR) + L" — Bộ gõ tiếng Việt (MIT)";
  g_hwnd = CreateWindowExW(0, MAIN_WND_CLASS, win_title.c_str(), style,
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
  SetTimer(g_hwnd, IDT_UPDATE_CHECK, 12000, nullptr);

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
