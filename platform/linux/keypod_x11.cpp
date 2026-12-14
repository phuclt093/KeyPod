// KeyPod X11 Direct Engine — Gõ tiếng Việt trực tiếp trên mọi ứng dụng X11 (Linux Mint, Ubuntu X11, XFCE, MATE...)
// Không cần cấu hình IBus hay Fcitx5; hoạt động ngay lập tức sau khi mở KeyPod!
// Cơ chế: XRecord (lắng nghe phím toàn cục + click chuột) + XTest + vòng tròn spare keycodes chống race MappingNotify.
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
KeyCode g_shift_l_kc = 0;
KeyCode g_shift_r_kc = 0;
std::vector<KeyCode> g_spare_pool;
size_t g_pool_cursor = 0;
std::atomic<bool> g_running{true};

keypod::Engine g_engine;
std::string g_cfg_path;
std::filesystem::file_time_type g_cfg_mtime{};
bool g_has_cfg_mtime = false;

std::mutex g_synth_mu;
std::deque<KeyCode> g_expected_press;
std::deque<KeyCode> g_expected_release;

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

std::vector<KeyCode> find_spare_keycodes(Display* dpy) {
  std::vector<KeyCode> pool;
  int min_kc = 0, max_kc = 0;
  XDisplayKeycodes(dpy, &min_kc, &max_kc);
  int syms_per_kc = 0;
  KeySym* map = XGetKeyboardMapping(dpy, static_cast<KeyCode>(min_kc), max_kc - min_kc + 1, &syms_per_kc);
  if (map && syms_per_kc > 0) {
    // Chọn các keycode trống (ưu tiên trong vùng 90..240 tương thích tốt với XKB/GTK3/Electron)
    for (int kc = std::min(max_kc, 240); kc >= std::max(min_kc, 90); --kc) {
      bool empty = true;
      int idx = (kc - min_kc) * syms_per_kc;
      for (int s = 0; s < syms_per_kc; ++s) {
        if (map[idx + s] != NoSymbol) { empty = false; break; }
      }
      if (empty) {
        pool.push_back(static_cast<KeyCode>(kc));
        if (pool.size() >= 12) break;
      }
    }
    XFree(map);
  }
  if (pool.empty()) pool.push_back(static_cast<KeyCode>(max_kc));
  return pool;
}

void inject_key_event(KeyCode kc, bool press) {
  {
    std::lock_guard<std::mutex> lk(g_synth_mu);
    if (press) g_expected_press.push_back(kc);
    else g_expected_release.push_back(kc);
  }
  XTestFakeKeyEvent(g_send_dpy, kc, press ? True : False, CurrentTime);
}

void inject_tap(KeyCode kc) {
  inject_key_event(kc, true);
  inject_key_event(kc, false);
}

KeyCode next_spare_keycode() {
  KeyCode kc = g_spare_pool[g_pool_cursor];
  g_pool_cursor = (g_pool_cursor + 1) % g_spare_pool.size();
  return kc;
}

// Gửi đồng loạt Backspace + chuỗi UTF-8 theo từng lô (chunk <= số spare keycodes)
// để tránh ghi đè slot khi chuỗi dài hơn số spare keycode (vd. macro nhiều chữ trên máy có ít slot trống).
void send_replacement(int backspaces, const std::string& utf8_text) {
  auto cps = keypod::tables::utf8_to_u32(utf8_text);

  // Bước 1: Gửi Backspace trước (tạm nhả ảo Shift nếu người dùng đang giữ Shift vật lý)
  bool had_shift_l = g_shift_l;
  bool had_shift_r = g_shift_r;
  if (backspaces > 0) {
    if (had_shift_l && g_shift_l_kc) inject_key_event(g_shift_l_kc, false);
    if (had_shift_r && g_shift_r_kc) inject_key_event(g_shift_r_kc, false);
    for (int i = 0; i < backspaces; ++i) {
      inject_tap(g_bs_kc);
    }
    if (had_shift_l && g_shift_l_kc) inject_key_event(g_shift_l_kc, true);
    if (had_shift_r && g_shift_r_kc) inject_key_event(g_shift_r_kc, true);
    XSync(g_send_dpy, False);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }

  if (cps.empty()) {
    XFlush(g_send_dpy);
    return;
  }

  // Bước 2: Chia chuỗi cần gõ thành từng lô nhỏ không vượt quá số spare keycode đang có
  const size_t pool_cap = std::max<size_t>(1, g_spare_pool.size());
  size_t pos = 0;
  while (pos < cps.size()) {
    std::vector<KeyCode> to_tap;
    size_t used_slots = 0;
    bool changed_map = false;

    while (pos < cps.size()) {
      char32_t cp = cps[pos];
      if (cp == U'\n') {
        KeyCode ret = XKeysymToKeycode(g_send_dpy, XK_Return);
        if (ret) to_tap.push_back(ret);
        ++pos;
        continue;
      }
      if (cp == U'\t') {
        KeyCode tab = XKeysymToKeycode(g_send_dpy, XK_Tab);
        if (tab) to_tap.push_back(tab);
        ++pos;
        continue;
      }
      if (used_slots >= pool_cap) {
        break;
      }
      KeySym ks = (cp >= 0x20 && cp <= 0x7E)
                      ? static_cast<KeySym>(cp)
                      : (0x01000000U | static_cast<KeySym>(cp));
      KeyCode slot = next_spare_keycode();
      // Gán cùng keysym cho cả 4 mức Shift/AltGr để luôn ra đúng chữ hoa/thường kể cả khi user đang giữ Shift
      KeySym syms[4] = {ks, ks, ks, ks};
      XChangeKeyboardMapping(g_send_dpy, slot, 4, syms, 1);
      changed_map = true;
      ++used_slots;
      to_tap.push_back(slot);
      ++pos;
    }

    if (changed_map) {
      XSync(g_send_dpy, False);
      // Chờ ngắn để GTK3 / Chromium / Electron kịp nhận MappingNotify trước khi nhận KeyPress
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    for (KeyCode kc : to_tap) {
      inject_tap(kc);
    }
    XSync(g_send_dpy, False);
    if (pos < cps.size()) {
      // Đảm bảo ứng dụng tiêu thụ xong lô hiện tại trước khi remap lại các spare keycode cho lô tiếp
      std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
  }
  XFlush(g_send_dpy);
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
    g_engine.reset();
    XRecordFreeData(data);
    return;
  }

  // Hỗ trợ cả phím số Numpad (0-9) khi gõ VNI
  char ch = 0;
  if (raw_ks >= XK_KP_0 && raw_ks <= XK_KP_9) {
    ch = static_cast<char>('0' + (raw_ks - XK_KP_0));
  } else {
    int shift_level = shift ? 1 : 0;
    KeySym ks = XkbKeycodeToKeysym(g_send_dpy, kc, 0, shift_level);
    if (ks >= 0x20 && ks <= 0x7E) {
      ch = static_cast<char>(ks);
      if (caps_lock_on()) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      }
    }
  }

  if (ch != 0) {
    auto res = g_engine.process_char(ch);
    if (res.handled) {
      send_replacement(res.backspace_count + 1, res.text);
    }
  } else if (raw_ks != NoSymbol) {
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
  g_shift_l_kc = XKeysymToKeycode(g_send_dpy, XK_Shift_L);
  g_shift_r_kc = XKeysymToKeycode(g_send_dpy, XK_Shift_R);
  g_spare_pool = find_spare_keycodes(g_send_dpy);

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
