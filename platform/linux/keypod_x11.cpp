// KeyPod X11 Direct Engine — Gõ tiếng Việt trực tiếp trên mọi ứng dụng X11 (Linux Mint, Ubuntu X11, XFCE, MATE...)
// Không cần cấu hình IBus hay Fcitx5; hoạt động ngay lập tức sau khi mở KeyPod!
// Cơ chế: XRecord (lắng nghe phím toàn cục + click chuột) + XTest (phát Backspace & Unicode keysym).
// Giấy phép: MIT License

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/record.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "keypod_core.hpp"
#include "viet_tables.hpp"

namespace {

Display* g_ctrl_dpy = nullptr;
Display* g_data_dpy = nullptr;
Display* g_send_dpy = nullptr;
XRecordContext g_rec_ctx = 0;

KeyCode g_bs_kc = 0;
KeyCode g_spare_kc = 0;
std::atomic<bool> g_running{true};

keypod::Engine g_engine;
std::string g_cfg_path;
std::filesystem::file_time_type g_cfg_mtime{};
bool g_has_cfg_mtime = false;

std::mutex g_synth_mu;
std::deque<KeyCode> g_expected_press;
std::deque<KeyCode> g_expected_release;

// Theo dõi trạng thái modifier thủ công từ XRecord (tránh gọi XQueryKeymap trên data_dpy)
bool g_shift_l = false, g_shift_r = false;
bool g_ctrl_l = false, g_ctrl_r = false;
bool g_alt_l = false, g_alt_r = false;
bool g_super_l = false, g_super_r = false;
bool g_ctrl_shift_armed = false;

void reload_config_if_changed(bool force = false) {
  std::error_code ec;
  bool exists = std::filesystem::exists(g_cfg_path, ec);
  if (!exists) {
    if (force) g_engine.set_config(keypod::load_config(g_cfg_path));
    return;
  }
  auto mt = std::filesystem::last_write_time(g_cfg_path, ec);
  if (ec) return;
  if (force || !g_has_cfg_mtime || mt != g_cfg_mtime) {
    g_cfg_mtime = mt;
    g_has_cfg_mtime = true;
    g_engine.set_config(keypod::load_config(g_cfg_path));
  }
}

void save_config_now() {
  keypod::save_config(g_engine.config(), g_cfg_path);
  std::error_code ec;
  auto mt = std::filesystem::last_write_time(g_cfg_path, ec);
  if (!ec) {
    g_cfg_mtime = mt;
    g_has_cfg_mtime = true;
  }
}

KeyCode find_spare_keycode(Display* dpy) {
  int min_kc = 0, max_kc = 0;
  XDisplayKeycodes(dpy, &min_kc, &max_kc);
  int syms_per_kc = 0;
  KeySym* map = XGetKeyboardMapping(dpy, static_cast<KeyCode>(min_kc), max_kc - min_kc + 1, &syms_per_kc);
  KeyCode found = 0;
  if (map && syms_per_kc > 0) {
    for (int kc = max_kc; kc >= min_kc; --kc) {
      bool empty = true;
      int idx = (kc - min_kc) * syms_per_kc;
      for (int s = 0; s < syms_per_kc; ++s) {
        if (map[idx + s] != NoSymbol) { empty = false; break; }
      }
      if (empty) {
        found = static_cast<KeyCode>(kc);
        break;
      }
    }
    XFree(map);
  }
  return found ? found : static_cast<KeyCode>(max_kc);
}

void inject_keycode(KeyCode kc) {
  {
    std::lock_guard<std::mutex> lk(g_synth_mu);
    g_expected_press.push_back(kc);
    g_expected_release.push_back(kc);
  }
  XTestFakeKeyEvent(g_send_dpy, kc, True, CurrentTime);
  XTestFakeKeyEvent(g_send_dpy, kc, False, CurrentTime);
  XFlush(g_send_dpy);
}

void send_unicode_codepoint(char32_t cp) {
  if (cp == U'\n') {
    KeyCode ret = XKeysymToKeycode(g_send_dpy, XK_Return);
    if (ret) inject_keycode(ret);
    return;
  }
  if (cp == U'\t') {
    KeyCode tab = XKeysymToKeycode(g_send_dpy, XK_Tab);
    if (tab) inject_keycode(tab);
    return;
  }
  KeySym ks = (cp >= 0x20 && cp <= 0x7E) ? static_cast<KeySym>(cp) : (0x01000000U | static_cast<KeySym>(cp));
  // Gán cùng keysym cho cả 4 mức Shift/AltGr để không bị ảnh hưởng nếu user đang giữ Shift hay CapsLock
  KeySym syms[4] = {ks, ks, ks, ks};
  XChangeKeyboardMapping(g_send_dpy, g_spare_kc, 4, syms, 1);
  XSync(g_send_dpy, False);
  inject_keycode(g_spare_kc);
  XSync(g_send_dpy, False);
}

void send_replacement(int backspaces, const std::string& utf8_text) {
  // Đợi nhẹ 1ms để app kịp xử lý phím gốc vừa nhấn trước khi nhận Backspace
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
  for (int i = 0; i < backspaces; ++i) {
    inject_keycode(g_bs_kc);
  }
  if (backspaces > 0) {
    XSync(g_send_dpy, False);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  auto cps = keypod::tables::utf8_to_u32(utf8_text);
  for (char32_t cp : cps) {
    send_unicode_codepoint(cp);
  }
}

bool consume_if_synthetic(bool is_press, KeyCode kc) {
  std::lock_guard<std::mutex> lk(g_synth_mu);
  auto& q = is_press ? g_expected_press : g_expected_release;
  auto it = std::find(q.begin(), q.end(), kc);
  if (it != q.end()) {
    q.erase(it);
    return true;
  }
  return false;
}

bool caps_lock_on() {
  XKeyboardState st{};
  XGetKeyboardControl(g_send_dpy, &st);
  return (st.led_mask & 1) != 0;
}

void record_callback(XPointer, XRecordInterceptData* data) {
  if (!data) return;
  if (data->category != XRecordFromServer) {
    XRecordFreeData(data);
    return;
  }

  const auto* ev = reinterpret_cast<const xEvent*>(data->data);
  uint8_t type = ev->u.u.type & 0x7F;
  KeyCode kc = ev->u.u.detail;

  if (type == ButtonPress) {
    g_engine.reset();
    XRecordFreeData(data);
    return;
  }

  if (type != KeyPress && type != KeyRelease) {
    XRecordFreeData(data);
    return;
  }

  bool is_press = (type == KeyPress);
  if (consume_if_synthetic(is_press, kc)) {
    XRecordFreeData(data);
    return;
  }

  KeySym raw_ks = XkbKeycodeToKeysym(g_send_dpy, kc, 0, 0);

  // Cập nhật trạng thái phím modifier
  auto update_mod = [&](KeySym ks, bool& flag) {
    if (raw_ks == ks) { flag = is_press; return true; }
    return false;
  };
  bool is_mod =
      update_mod(XK_Shift_L, g_shift_l) || update_mod(XK_Shift_R, g_shift_r) ||
      update_mod(XK_Control_L, g_ctrl_l) || update_mod(XK_Control_R, g_ctrl_r) ||
      update_mod(XK_Alt_L, g_alt_l) || update_mod(XK_Alt_R, g_alt_r) ||
      update_mod(XK_Super_L, g_super_l) || update_mod(XK_Super_R, g_super_r);

  bool shift = g_shift_l || g_shift_r;
  bool ctrl = g_ctrl_l || g_ctrl_r;
  bool alt = g_alt_l || g_alt_r;
  bool super_k = g_super_l || g_super_r;

  // Phím tắt Ctrl+Shift (nhấn rồi thả không kèm phím khác) đổi chế độ V/E
  if (is_mod) {
    if (ctrl && shift && !alt && !super_k) {
      g_ctrl_shift_armed = true;
    } else if (g_ctrl_shift_armed && !ctrl && !shift) {
      g_ctrl_shift_armed = false;
      reload_config_if_changed();
      g_engine.toggle_enabled();
      save_config_now();
    } else if (alt || super_k) {
      g_ctrl_shift_armed = false;
    }
    XRecordFreeData(data);
    return;
  }

  g_ctrl_shift_armed = false;
  if (!is_press) {
    XRecordFreeData(data);
    return;
  }

  reload_config_if_changed();

  // Alt+Z đổi chế độ V/E
  if (alt && !ctrl && !super_k && (raw_ks == XK_z || raw_ks == XK_Z)) {
    g_engine.toggle_enabled();
    save_config_now();
    XRecordFreeData(data);
    return;
  }

  // Không can thiệp tổ hợp Ctrl / Alt / Super
  if (ctrl || alt || super_k) {
    g_engine.reset();
    XRecordFreeData(data);
    return;
  }

  if (!g_engine.enabled()) {
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_BackSpace) {
    auto res = g_engine.process_backspace();
    if (res.handled) {
      // Phím BackSpace gốc đã xóa 1 ký tự rồi → giảm 1
      send_replacement(std::max(0, res.backspace_count - 1), res.text);
    }
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_Escape) {
    auto res = g_engine.restore_raw();
    if (res.handled) {
      send_replacement(res.backspace_count, res.text);
    } else {
      g_engine.reset();
    }
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_Return || raw_ks == XK_KP_Enter || raw_ks == XK_Tab ||
      raw_ks == XK_Left || raw_ks == XK_Right || raw_ks == XK_Up || raw_ks == XK_Down ||
      raw_ks == XK_Home || raw_ks == XK_End || raw_ks == XK_Page_Up || raw_ks == XK_Page_Down ||
      raw_ks == XK_Delete) {
    // Enter/Tab đã đi vào app nên chỉ reset buffer sạch sẽ
    g_engine.reset();
    XRecordFreeData(data);
    return;
  }

  // Dịch keycode + Shift/CapsLock sang ký tự ASCII in được (0x20..0x7E)
  int shift_level = shift ? 1 : 0;
  KeySym ks = XkbKeycodeToKeysym(g_send_dpy, kc, 0, shift_level);
  if (ks >= 0x20 && ks <= 0x7E) {
    char ch = static_cast<char>(ks);
    if (caps_lock_on()) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
      else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    auto res = g_engine.process_char(ch);
    if (res.handled) {
      // Ký tự gốc `ch` đã đi vào app → cần xóa thêm 1 ký tự
      send_replacement(res.backspace_count + 1, res.text);
    }
  } else if (ks != NoSymbol) {
    g_engine.reset();
  }

  XRecordFreeData(data);
}

void handle_signal(int) {
  g_running = false;
  if (g_ctrl_dpy && g_rec_ctx) {
    XRecordDisableContext(g_ctrl_dpy, g_rec_ctx);
    XFlush(g_ctrl_dpy);
  }
}

}  // namespace

int main() {
  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);

  g_cfg_path = keypod::default_config_path();
  reload_config_if_changed(true);

  g_ctrl_dpy = XOpenDisplay(nullptr);
  g_data_dpy = XOpenDisplay(nullptr);
  g_send_dpy = XOpenDisplay(nullptr);
  if (!g_ctrl_dpy || !g_data_dpy || !g_send_dpy) {
    std::cerr << "KeyPod X11: Không kết nối được X11 Display.\n";
    return 1;
  }

  int major = 0, minor = 0;
  if (!XRecordQueryVersion(g_ctrl_dpy, &major, &minor)) {
    std::cerr << "KeyPod X11: X Server không hỗ trợ XRecord extension.\n";
    return 1;
  }

  g_bs_kc = XKeysymToKeycode(g_send_dpy, XK_BackSpace);
  g_spare_kc = find_spare_keycode(g_send_dpy);

  XRecordClientSpec clients = XRecordAllClients;
  XRecordRange* range = XRecordAllocRange();
  if (!range) return 1;
  range->device_events.first = KeyPress;
  range->device_events.last = ButtonPress;

  g_rec_ctx = XRecordCreateContext(g_ctrl_dpy, 0, &clients, 1, &range, 1);
  XFree(range);
  if (!g_rec_ctx) {
    std::cerr << "KeyPod X11: Không tạo được XRecord context.\n";
    return 1;
  }

  XSync(g_ctrl_dpy, False);
  XRecordEnableContext(g_data_dpy, g_rec_ctx, record_callback, nullptr);

  XRecordFreeContext(g_ctrl_dpy, g_rec_ctx);
  XCloseDisplay(g_send_dpy);
  XCloseDisplay(g_data_dpy);
  XCloseDisplay(g_ctrl_dpy);
  return 0;
}
