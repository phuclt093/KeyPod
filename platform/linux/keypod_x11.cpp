// KeyPod X11 Direct Engine — Gõ tiếng Việt siêu nhanh & chính xác khi gõ nhanh trên mọi ứng dụng X11
// Không cần cấu hình IBus hay Fcitx5; hoạt động ngay lập tức sau khi mở KeyPod!
// Tối ưu tốc độ & chống mất chữ / mất dấu khi gõ nhanh (Key Rollover):
//   - Đọc XQueryKeymap trực tiếp từ X Server trước khi gửi phím: tự nhả phím đang bị ngón tay giữ trước khi tap
//     -> chống X11 nuốt KeyPress (sửa lỗi "mình"->"mìn", "nguyên"->"nguyê") & không để sót entry bẩn trong queue
//   - Thực hiện XChangeKeyboardMapping + đồng bộ TRƯỚC khi gửi BackSpace (thời gian chờ tùy bộ gõ)
//   - Gõ trực tiếp keycode vật lý cho mọi ký tự ASCII (0 MappingNotify, 0ms sleep)
//   - Tái sử dụng & dọn sạch toàn bộ spare slots (kể cả sau restart/upgrade) + Pre-warm top chữ tiếng Việt phổ biến
//   - Cache CapsLock & throttle đọc config + tự dọn synthetic queue theo thời gian
// Giấy phép: MIT License

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/record.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <cstdlib>
#include "x11_timing.hpp"
#include "x11_pending.hpp"
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>
#include <cerrno>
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

using SteadyClock = std::chrono::steady_clock;

struct AsciiKeyInfo {
  KeyCode kc = 0;
  bool need_shift = false;
  bool is_letter = false;
};

struct SpareSlot {
  KeyCode kc = 0;
  KeySym sym = NoSymbol;
  uint64_t last_used = 0;
};

struct SynthEntry {
  KeyCode kc = 0;
  SteadyClock::time_point ts{};
};

Display* g_ctrl_dpy = nullptr;
Display* g_data_dpy = nullptr;
Display* g_send_dpy = nullptr;
XRecordContext g_rec_ctx = 0;

KeyCode g_bs_kc = 0;
KeyCode g_shift_l_kc = 0;
KeyCode g_shift_r_kc = 0;
std::array<AsciiKeyInfo, 128> g_ascii_map{};
std::array<bool, 256> g_phys_down{};
std::vector<SpareSlot> g_spare_slots;
uint64_t g_lru_clock = 0;
std::atomic<bool> g_running{true};

keypod::Engine g_engine;
keypod::PendingEdit pending;
const auto timing = keypod::X11Timing::select(
    std::getenv("GTK_IM_MODULE"), std::getenv("XMODIFIERS"), std::getenv("KEYPOD_X11_TIMING"));
std::string g_cfg_path;
std::filesystem::file_time_type g_cfg_mtime{};
bool g_has_cfg_mtime = false;
SteadyClock::time_point g_last_cfg_check{};

std::mutex g_synth_mu;
std::deque<SynthEntry> g_expected_press;
std::deque<SynthEntry> g_expected_release;

bool g_shift_l = false, g_shift_r = false;
bool g_ctrl_l = false, g_ctrl_r = false;
bool g_alt_l = false, g_alt_r = false;
bool g_super_l = false, g_super_r = false;
bool g_ctrl_shift_armed = false;
bool g_alt_z_latched = false;

bool g_caps_lock = false;
SteadyClock::time_point g_last_caps_sync{};

void sync_caps_lock(bool force = false) {
  auto now = SteadyClock::now();
  if (!force && (now - g_last_caps_sync) < std::chrono::milliseconds(2000)) {
    return;
  }
  g_last_caps_sync = now;
  XKeyboardState st{};
  XGetKeyboardControl(g_send_dpy, &st);
  g_caps_lock = (st.led_mask & 1) != 0;
}

void reload_config_if_changed(bool force = false) {
  auto now = SteadyClock::now();
  if (!force && (now - g_last_cfg_check) < std::chrono::milliseconds(800)) {
    return;
  }
  g_last_cfg_check = now;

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
  g_last_cfg_check = SteadyClock::now();
}

void build_ascii_keymap(Display* dpy) {
  g_ascii_map.fill(AsciiKeyInfo{});
  int min_kc = 0, max_kc = 0;
  XDisplayKeycodes(dpy, &min_kc, &max_kc);
  for (int kc = min_kc; kc <= max_kc; ++kc) {
    KeySym s0 = XkbKeycodeToKeysym(dpy, static_cast<KeyCode>(kc), 0, 0);
    KeySym s1 = XkbKeycodeToKeysym(dpy, static_cast<KeyCode>(kc), 0, 1);
    if (s0 >= 0x20 && s0 <= 0x7E && g_ascii_map[s0].kc == 0) {
      bool letter = (s0 >= 'a' && s0 <= 'z') || (s0 >= 'A' && s0 <= 'Z');
      g_ascii_map[s0] = AsciiKeyInfo{static_cast<KeyCode>(kc), false, letter};
    }
    if (s1 >= 0x20 && s1 <= 0x7E && g_ascii_map[s1].kc == 0) {
      bool letter = (s1 >= 'a' && s1 <= 'z') || (s1 >= 'A' && s1 <= 'Z');
      g_ascii_map[s1] = AsciiKeyInfo{static_cast<KeyCode>(kc), true, letter};
    }
  }
}

inline KeySym cp_to_x11_keysym(char32_t cp) {
  // Theo chuẩn X11 KeySym: Latin-1 (0x0020..0x007E và 0x00A0..0x00FF như à,á,â,ê,ô,ó,ì,ú...) dùng trực tiếp codepoint,
  // còn ký tự >= 0x0100 (đ,ă,ơ,ư,ạ,ế,ệ,ộ...) dùng chuẩn 0x01000000 | cp (tương thích 100% Firefox GTK3/XKB & XIM!)
  if ((cp >= 0x20 && cp <= 0x7E) || (cp >= 0xA0 && cp <= 0xFF)) {
    return static_cast<KeySym>(cp);
  }
  return 0x01000000U | static_cast<KeySym>(cp);
}

inline bool is_keypod_viet_keysym(KeySym s) {
  return ((s & 0xFF000000U) == 0x01000000U) || (s >= 0x00A0U && s <= 0x00FFU);
}

bool is_reusable_keypod_slot(int kc, const KeySym* row, int syms_per_kc) {
  bool all_empty = true;
  for (int s = 0; s < syms_per_kc; ++s) {
    if (row[s] != NoSymbol) {
      all_empty = false;
      break;
    }
  }
  if (all_empty) return true;

  // Tái nhận diện slot do phiên KeyPod trước đó ánh xạ ({ks, ks, ks, ks}) để không bị tụt về 1 slot sau restart/upgrade
  KeySym s0 = row[0];
  if (s0 == NoSymbol || syms_per_kc < 4) return false;
  for (int s = 1; s < 4; ++s) {
    if (row[s] != s0) return false;
  }
  for (int s = 4; s < syms_per_kc; ++s) {
    if (row[s] != NoSymbol && row[s] != s0) return false;
  }
  if (is_keypod_viet_keysym(s0)) {
    return true;
  }
  // Tái thu hồi cả slot ASCII cũ (v1.0.6–v1.0.8) ở keycode >= 90 khi ký tự đó đã có phím vật lý chuẩn
  if (kc >= 90 && s0 >= 0x20 && s0 <= 0x7E &&
      g_ascii_map[s0].kc != 0 && g_ascii_map[s0].kc != static_cast<KeyCode>(kc)) {
    return true;
  }
  return false;
}

std::vector<SpareSlot> find_spare_slots(Display* dpy) {
  std::vector<SpareSlot> pool;
  int min_kc = 0, max_kc = 0;
  XDisplayKeycodes(dpy, &min_kc, &max_kc);
  int syms_per_kc = 0;
  KeySym* map = XGetKeyboardMapping(dpy, static_cast<KeyCode>(min_kc), max_kc - min_kc + 1, &syms_per_kc);
  if (map && syms_per_kc > 0) {
    auto try_add = [&](int kc) {
      if (kc < min_kc || kc > max_kc || pool.size() >= 24) return;
      const KeySym* row = map + (kc - min_kc) * syms_per_kc;
      if (is_reusable_keypod_slot(kc, row, syms_per_kc)) {
        KeySym existing = (row[0] != NoSymbol && is_keypod_viet_keysym(row[0])) ? row[0] : NoSymbol;
        pool.push_back(SpareSlot{static_cast<KeyCode>(kc), existing, 0});
      }
    };
    for (int kc = std::min(max_kc, 248); kc >= std::max(min_kc, 90); --kc) {
      try_add(kc);
    }
    XFree(map);
  }
  if (pool.empty()) {
    pool.push_back(SpareSlot{static_cast<KeyCode>(max_kc), NoSymbol, 0});
  }
  return pool;
}

// Xác minh trực tiếp trên X Server (~0.03ms) rằng slot vẫn đang giữ đúng keysym ks
// (chống mất chữ khi Cinnamon / Fcitx / setxkbmap / khóa màn hình tự reset keymap X11 về NoSymbol!)
bool slot_matches_server(Display* dpy, KeyCode kc, KeySym expected_ks) {
  int syms_per_kc = 0;
  KeySym* row = XGetKeyboardMapping(dpy, kc, 1, &syms_per_kc);
  if (!row) return false;
  bool ok = (syms_per_kc > 0 && row[0] == expected_ks);
  if (ok && syms_per_kc >= 2 && row[1] != expected_ks && row[1] != NoSymbol) {
    ok = false;
  }
  XFree(row);
  return ok;
}

void prewarm_common_vietnamese(Display* dpy);

bool drain_mapping_events(Display* dpy, bool resync_if_changed) {
  bool saw_kbd_change = false;
  while (XPending(dpy) > 0) {
    XEvent xev;
    XNextEvent(dpy, &xev);
    if (xev.type == MappingNotify && xev.xmapping.request == MappingKeyboard) {
      XRefreshKeyboardMapping(&xev.xmapping);
      saw_kbd_change = true;
    }
  }
  if (saw_kbd_change && resync_if_changed) {
    build_ascii_keymap(dpy);
    int min_kc = 0, max_kc = 0;
    XDisplayKeycodes(dpy, &min_kc, &max_kc);
    int syms_per_kc = 0;
    KeySym* map = XGetKeyboardMapping(dpy, static_cast<KeyCode>(min_kc), max_kc - min_kc + 1, &syms_per_kc);
    if (map && syms_per_kc > 0) {
      for (auto& slot : g_spare_slots) {
        if (slot.kc >= min_kc && slot.kc <= max_kc) {
          KeySym live = map[(slot.kc - min_kc) * syms_per_kc];
          if (live != slot.sym) {
            slot.sym = (live != NoSymbol && is_keypod_viet_keysym(live)) ? live : NoSymbol;
          }
        }
      }
      XFree(map);
    }
  }
  return saw_kbd_change;
}

// Ánh xạ sẵn các chữ tiếng Việt có tần suất cao nhất ngay lúc khởi động (hoặc khi desktop vừa reset keymap)
void prewarm_common_vietnamese(Display* dpy) {
  static constexpr char32_t COMMON_VIET[] = {
      U'đ', U'à', U'á', U'ó', U'ô', U'ê', U'â', U'ơ',
      U'ư', U'ă', U'ạ', U'ì', U'ế', U'ệ', U'ộ', U'ớ',
      U'ờ', U'ấ', U'ề', U'ị', U'ể', U'ố', U'ứ', U'ừ',
  };
  size_t n = std::min(g_spare_slots.size(), sizeof(COMMON_VIET) / sizeof(COMMON_VIET[0]));
  bool changed = false;
  for (size_t i = 0; i < n; ++i) {
    KeySym ks = cp_to_x11_keysym(COMMON_VIET[i]);
    if (g_spare_slots[i].sym != ks) {
      KeySym syms[4] = {ks, ks, ks, ks};
      XChangeKeyboardMapping(dpy, g_spare_slots[i].kc, 4, syms, 1);
      g_spare_slots[i].sym = ks;
      changed = true;
    }
    g_spare_slots[i].last_used = ++g_lru_clock;
  }
  if (changed) {
    XSync(dpy, False);
    drain_mapping_events(dpy, false);
  }
}

void restore_slots_if_wiped(Display* dpy) {
  if (g_spare_slots.empty()) return;
  size_t empty_cnt = 0;
  for (const auto& s : g_spare_slots) {
    if (s.sym == NoSymbol) ++empty_cnt;
  }
  // Nếu Cinnamon / ibus-daemon vừa xóa trắng keymap khi chuyển cửa sổ sang Firefox,
  // nạp lại đồng loạt 1 lần ngay lúc người dùng click để lúc gõ có 0ms delay & 0 MappingNotify!
  if (empty_cnt * 2 >= g_spare_slots.size()) {
    prewarm_common_vietnamese(dpy);
  }
}

void prune_stale_synth_locked(std::deque<SynthEntry>& q, SteadyClock::time_point now) {
  while (!q.empty() && (now - q.front().ts) > std::chrono::milliseconds(250)) {
    q.pop_front();
  }
  while (q.size() > 96) {
    q.pop_front();
  }
}

void inject_key_event(KeyCode kc, bool press) {
  auto now = SteadyClock::now();
  {
    std::lock_guard<std::mutex> lk(g_synth_mu);
    auto& q = press ? g_expected_press : g_expected_release;
    prune_stale_synth_locked(q, now);
    q.push_back(SynthEntry{kc, now});
  }
  XTestFakeKeyEvent(g_send_dpy, kc, press ? True : False, CurrentTime);
}

struct PlannedKey {
  KeyCode kc = 0;
  bool is_ascii_phys = false;
  bool need_shift = false;
  bool is_letter = false;
};

int acquire_spare_slot(KeySym ks, const std::vector<bool>& pinned, bool& needs_remap) {
  for (size_t i = 0; i < g_spare_slots.size(); ++i) {
    if (g_spare_slots[i].sym == ks) {
      g_spare_slots[i].last_used = ++g_lru_clock;
      needs_remap = false;
      return static_cast<int>(i);
    }
  }
  int best = -1;
  uint64_t best_ts = UINT64_MAX;
  for (size_t i = 0; i < g_spare_slots.size(); ++i) {
    if (pinned[i]) continue;
    if (g_spare_slots[i].sym == NoSymbol) {
      best = static_cast<int>(i);
      break;
    }
    if (g_spare_slots[i].last_used < best_ts) {
      best_ts = g_spare_slots[i].last_used;
      best = static_cast<int>(i);
    }
  }
  if (best < 0) return -1;
  needs_remap = true;
  return best;
}

// New physical keys can arrive while X11 prepares a replacement. Retry
// before the first edit only: replaying a partially sent batch is unsafe.
bool record_ready() {
  pollfd fd{XConnectionNumber(g_data_dpy), POLLIN, 0};
  return poll(&fd, 1, 0) > 0 && (fd.revents & POLLIN);
}

bool send_replacement(int backspaces, const std::string& utf8_text, bool retry) {
  auto cps = keypod::tables::utf8_to_u32(utf8_text);

  char x_keys[32] = {};
  bool has_x_keys = false;
  bool phys_shift_l = g_shift_l;
  bool phys_shift_r = g_shift_r;
  bool cur_shift_l = phys_shift_l;
  bool cur_shift_r = phys_shift_r;

  auto is_down_in_x = [&](KeyCode kc) -> bool {
    return (x_keys[kc >> 3] & (1 << (kc & 7))) != 0;
  };
  auto set_down_in_x = [&](KeyCode kc, bool down) {
    if (down) {
      x_keys[kc >> 3] |= static_cast<char>(1 << (kc & 7));
    } else {
      x_keys[kc >> 3] &= static_cast<char>(~(1 << (kc & 7)));
    }
  };
  auto refresh_x_keymap = [&]() {
    XQueryKeymap(g_send_dpy, x_keys);
    has_x_keys = true;
    phys_shift_l = g_shift_l_kc ? is_down_in_x(g_shift_l_kc) : false;
    phys_shift_r = g_shift_r_kc ? is_down_in_x(g_shift_r_kc) : false;
    cur_shift_l = phys_shift_l;
    cur_shift_r = phys_shift_r;
    g_shift_l = phys_shift_l;
    g_shift_r = phys_shift_r;
  };
  auto safe_inject = [&](KeyCode kc, bool press) {
    if (kc == 0) return;
    if (!has_x_keys) refresh_x_keymap();
    // Chỉ inject khi trạng thái thực tế trong X Server khác đích -> X11 không bao giờ nuốt (NO-OP)
    // và queue g_expected_press/release không bao giờ bị tồn đọng entry bẩn ăn mất phím thật tiếp theo!
    if (is_down_in_x(kc) == press) return;
    set_down_in_x(kc, press);
    g_phys_down[kc] = press;
    inject_key_event(kc, press);
  };
  auto safe_tap = [&](KeyCode kc) {
    if (kc == 0) return;
    if (!has_x_keys) refresh_x_keymap();
    if (is_down_in_x(kc)) {
      safe_inject(kc, false);
    }
    safe_inject(kc, true);
    safe_inject(kc, false);
  };

  auto set_virtual_shift = [&](bool want_shift) {
    bool has_shift = cur_shift_l || cur_shift_r;
    if (want_shift == has_shift) return;
    if (want_shift) {
      if (g_shift_l_kc) {
        safe_inject(g_shift_l_kc, true);
        cur_shift_l = true;
      }
    } else {
      if (cur_shift_l && g_shift_l_kc) {
        safe_inject(g_shift_l_kc, false);
        cur_shift_l = false;
      }
      if (cur_shift_r && g_shift_r_kc) {
        safe_inject(g_shift_r_kc, false);
        cur_shift_r = false;
      }
    }
  };

  auto restore_physical_shift = [&]() {
    if (cur_shift_l != phys_shift_l && g_shift_l_kc) {
      safe_inject(g_shift_l_kc, phys_shift_l);
      cur_shift_l = phys_shift_l;
    }
    if (cur_shift_r != phys_shift_r && g_shift_r_kc) {
      safe_inject(g_shift_r_kc, phys_shift_r);
      cur_shift_r = phys_shift_r;
    }
  };

  if (cps.empty()) {
    if (backspaces > 0) {
      refresh_x_keymap();
      if (record_ready()) return false;
      set_virtual_shift(false);
      for (int i = 0; i < backspaces; ++i) safe_tap(g_bs_kc);
      restore_physical_shift();
      XFlush(g_send_dpy);
    }
    return true;
  }

  // Đồng bộ lại cache ngay nếu desktop (Cinnamon/Fcitx/setxkbmap) vừa tự reset keymap X11
  drain_mapping_events(g_send_dpy, true);

  // Luôn chuẩn bị XChangeKeyboardMapping của lô đầu tiên TRƯỚC KHI gửi BackSpace
  // để giảm nguy cơ phím tiếp theo chen vào giữa.
  bool sent_backspaces = false;
  size_t pos = 0;

  while (pos < cps.size()) {
    const bool first_batch = pos == 0;
    std::vector<PlannedKey> batch;
    std::vector<bool> pinned(g_spare_slots.size(), false);
    bool changed_map = false;

    while (pos < cps.size()) {
      char32_t cp = cps[pos];
      if (cp == U'\n') {
        KeyCode ret = XKeysymToKeycode(g_send_dpy, XK_Return);
        if (ret) batch.push_back(PlannedKey{ret, true, false, false});
        ++pos;
        continue;
      }
      if (cp == U'\t') {
        KeyCode tab = XKeysymToKeycode(g_send_dpy, XK_Tab);
        if (tab) batch.push_back(PlannedKey{tab, true, false, false});
        ++pos;
        continue;
      }
      if (cp >= 0x20 && cp <= 0x7E && g_ascii_map[cp].kc != 0) {
        const auto& info = g_ascii_map[cp];
        batch.push_back(PlannedKey{info.kc, true, info.need_shift, info.is_letter});
        ++pos;
        continue;
      }

      KeySym ks = cp_to_x11_keysym(cp);
      bool needs_remap = false;
      int slot_idx = acquire_spare_slot(ks, pinned, needs_remap);
      if (slot_idx < 0) {
        break;
      }
      pinned[slot_idx] = true;
      // Dù cache báo khớp, luôn kiểm tra thực tế trên X Server (~0.03ms) để không bao giờ bắn slot rỗng NoSymbol!
      if (!needs_remap && !slot_matches_server(g_send_dpy, g_spare_slots[slot_idx].kc, ks)) {
        needs_remap = true;
      }
      if (needs_remap) {
        KeySym syms[4] = {ks, ks, ks, ks};
        XChangeKeyboardMapping(g_send_dpy, g_spare_slots[slot_idx].kc, 4, syms, 1);
        g_spare_slots[slot_idx].sym = ks;
        g_spare_slots[slot_idx].last_used = ++g_lru_clock;
        changed_map = true;
      }
      batch.push_back(PlannedKey{g_spare_slots[slot_idx].kc, false, false, false});
      ++pos;
    }

    // No spare keycode: leave the original keystroke intact instead of looping.
    if (batch.empty() && pos < cps.size()) {
      g_engine.reset();
      return true;
    }
    if (changed_map && !timing.fast) {
      XSync(g_send_dpy, False);
      drain_mapping_events(g_send_dpy, false);
    }
    const bool erase = !sent_backspaces && backspaces > 0;
    const int before = timing.before_ms(changed_map, erase && !retry);
    if (before) std::this_thread::sleep_for(std::chrono::milliseconds(before));
    // XQueryKeymap also waits for preceding mapping changes on this connection.
    refresh_x_keymap();
    if (changed_map && timing.fast) drain_mapping_events(g_send_dpy, false);

    if (first_batch && record_ready()) return false;

    // Keep BackSpace and the new text in the same X11 flush for both modes.
    if (erase) {
      set_virtual_shift(false);
      for (int i = 0; i < backspaces; ++i) safe_tap(g_bs_kc);
      sent_backspaces = true;
    }

    for (const auto& pk : batch) {
      if (pk.is_ascii_phys) {
        bool want_shift = pk.is_letter ? (pk.need_shift != g_caps_lock) : pk.need_shift;
        set_virtual_shift(want_shift);
        safe_tap(pk.kc);
      } else {
        safe_tap(pk.kc);
      }
    }

    restore_physical_shift();

    if (pos < cps.size()) {
      XSync(g_send_dpy, False);
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
  }

  XFlush(g_send_dpy);
  return true;
}

bool consume_if_synthetic(bool is_press, KeyCode kc) {
  auto now = SteadyClock::now();
  std::lock_guard<std::mutex> lk(g_synth_mu);
  auto& q = is_press ? g_expected_press : g_expected_release;
  prune_stale_synth_locked(q, now);
  auto it = std::find_if(q.begin(), q.end(), [kc](const SynthEntry& e) { return e.kc == kc; });
  if (it != q.end()) {
    q.erase(it);
    return true;
  }
  return false;
}

bool input_waiting_for_pending_edit() {
  return (pending.erase > 0 || !pending.suffix.empty()) && record_ready();
}

bool flush_pending(bool retry) {
  if ((pending.erase > 0 || !pending.suffix.empty()) &&
      !send_replacement(pending.erase, pending.text(), retry)) return false;
  pending = {};
  return true;
}

void reset_input() {
  pending = {};
  g_engine.reset();
}

void process_record(XPointer, XRecordInterceptData* data) {
  if (!data) return;
  if (data->category != XRecordFromServer) {
    XRecordFreeData(data);
    return;
  }

  const auto* ev = reinterpret_cast<const xEvent*>(data->data);
  uint8_t type = ev->u.u.type & 0x7F;
  KeyCode kc = ev->u.u.detail;

  if (type == ButtonPress) {
    g_ctrl_shift_armed = false;
    // Chỉ reset từ khi click chuột thật (trái/giữa/phải = 1/2/3), bỏ qua cuộn bánh xe (4..7)
    if (kc >= 1 && kc <= 3) {
      reset_input();
      if (drain_mapping_events(g_send_dpy, true)) {
        restore_slots_if_wiped(g_send_dpy);
      }
    }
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

  // Cập nhật trạng thái phím vật lý (dùng để chống X11 nuốt KeyPress khi Key Rollover)
  g_phys_down[kc] = is_press;

  KeySym raw_ks = XkbKeycodeToKeysym(g_send_dpy, kc, 0, 0);

  if (raw_ks == XK_Caps_Lock) {
    if (!is_press) {
      sync_caps_lock(true);
    }
    XRecordFreeData(data);
    return;
  }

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
    if (!alt) g_alt_z_latched = false;
    if ((ctrl || alt || super_k) && (pending.erase || !pending.suffix.empty())) reset_input();
    if (ctrl && shift && !alt && !super_k) {
      g_ctrl_shift_armed = true;
    } else if (g_ctrl_shift_armed && !ctrl && !shift) {
      g_ctrl_shift_armed = false;
      reload_config_if_changed(true);
      g_engine.toggle_enabled();
      save_config_now();
    } else if (alt || super_k) {
      g_ctrl_shift_armed = false;
    }
    XRecordFreeData(data);
    return;
  }

  const bool z_key = raw_ks == XK_z || raw_ks == XK_Z;
  g_ctrl_shift_armed = false;
  if (!is_press) {
    XRecordFreeData(data);
    return;
  }

  reload_config_if_changed(false);

  // XRecord can deliver auto-repeat as full release/press pairs. Rearm on Alt up.
  if (alt && !ctrl && !super_k && z_key) {
    if (g_alt_z_latched) {
      XRecordFreeData(data);
      return;
    }
    g_alt_z_latched = true;
    g_engine.toggle_enabled();
    save_config_now();
    XRecordFreeData(data);
    return;
  }

  if (ctrl || alt || super_k) {
    reset_input();
    XRecordFreeData(data);
    return;
  }

  if (!g_engine.enabled()) {
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_BackSpace) {
    auto res = g_engine.process_backspace();
    pending.backspace(res);
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_Escape) {
    auto res = g_engine.restore_raw();
    if (res.handled) {
      pending.replace(res.backspace_count, res.text);
    } else {
      reset_input();
    }
    XRecordFreeData(data);
    return;
  }

  if (raw_ks == XK_Return || raw_ks == XK_KP_Enter || raw_ks == XK_Tab ||
      raw_ks == XK_Left || raw_ks == XK_Right || raw_ks == XK_Up || raw_ks == XK_Down ||
      raw_ks == XK_Home || raw_ks == XK_End || raw_ks == XK_Page_Up || raw_ks == XK_Page_Down ||
      raw_ks == XK_Delete) {
    reset_input();
    XRecordFreeData(data);
    return;
  }

  // Hỗ trợ cả phím số Numpad (0-9) khi gõ VNI
  char ch = 0;
  // Level zero is usually KP_Down for keypad 2. Resolve NumLock and
  // Shift from this event, not from the current keyboard state.
  if (raw_ks >= XK_KP_Home && raw_ks <= XK_KP_Delete) {
    unsigned int consumed = 0;
    KeySym resolved = NoSymbol;
    if (XkbLookupKeySym(g_send_dpy, kc, ev->u.keyButtonPointer.state, &consumed, &resolved))
      raw_ks = resolved;
  }
  if (raw_ks >= XK_KP_0 && raw_ks <= XK_KP_9) {
    ch = static_cast<char>('0' + (raw_ks - XK_KP_0));
  } else {
    KeySym ks = shift ? XkbKeycodeToKeysym(g_send_dpy, kc, 0, 1) : raw_ks;
    if (ks >= 0x20 && ks <= 0x7E) {
      ch = static_cast<char>(ks);
      if (g_caps_lock) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      }
    }
  }

  if (ch != 0) {
    auto res = g_engine.process_char(ch);
    pending.type(ch, res);
  } else if (raw_ks != NoSymbol) {
    reset_input();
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
  g_phys_down.fill(false);
  build_ascii_keymap(g_send_dpy);
  g_spare_slots = find_spare_slots(g_send_dpy);
  prewarm_common_vietnamese(g_send_dpy);
  sync_caps_lock(true);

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
  if (!XRecordEnableContextAsync(g_data_dpy, g_rec_ctx, process_record, nullptr)) return 1;
  // Observe completed settings writes, including atomic replacement.
  // Keep the periodic mtime check as a fallback on unsupported filesystems.
  int config_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (config_fd >= 0 && inotify_add_watch(config_fd,
      std::filesystem::path(g_cfg_path).parent_path().c_str(), IN_CLOSE_WRITE | IN_MOVED_TO) < 0) {
    close(config_fd);
    config_fd = -1;
  }
  pollfd fds[] = {{XConnectionNumber(g_data_dpy), POLLIN, 0}, {config_fd, POLLIN, 0}};
  bool retry = false;
  while (g_running) {
    XRecordProcessReplies(g_data_dpy);
    // Drain ordinary display events too, otherwise XPending can stop
    // reading record replies when a MappingNotify is queued.
    while (XPending(g_data_dpy)) {
      XEvent ev;
      XNextEvent(g_data_dpy, &ev);
    }
    // Preserve retry so compat still waits once before the first actual edit.
    if (input_waiting_for_pending_edit()) continue;
    // A key release during the compatibility delay must not restart the delay.
    retry = !flush_pending(retry);
    if (retry) continue;
    if (!g_running) break;
    if (poll(fds, 2, -1) < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) break;
    if (fds[1].revents & POLLIN) {
      char events[4096];
      while (read(config_fd, events, sizeof events) > 0) {}
      g_last_cfg_check = {};
      reload_config_if_changed(false);
    }
  }
  if (config_fd >= 0) close(config_fd);
  XRecordFreeContext(g_ctrl_dpy, g_rec_ctx);
  XCloseDisplay(g_send_dpy);
  XCloseDisplay(g_data_dpy);
  XCloseDisplay(g_ctrl_dpy);
  return 0;
}
