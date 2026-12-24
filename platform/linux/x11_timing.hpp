#pragma once
#include <algorithm>
#include <string_view>

namespace keypod {
struct X11Timing {
  bool fast;

  // Prefer the GTK setting: Firefox may use IBus even if XMODIFIERS points to Fcitx.
  static X11Timing select(const char* gtk, const char* modifiers, const char* mode) {
    const std::string_view override_mode = mode ? mode : "";
    if (override_mode == "compat") return {false};
    if (override_mode == "fast") return {true};
    const std::string_view im = gtk && *gtk ? gtk : (modifiers ? modifiers : "");
    return {im == "fcitx" || im == "fcitx5" || im == "@im=fcitx" || im == "@im=fcitx5"};
  }

  int before_ms(bool remap, bool erase) const {
    if (remap) return fast ? 0 : 20;
    return erase && !fast ? 14 : 0;
  }
  int after_ms(int count) const {
    return fast || !count ? 0 : std::min(32, 10 + count * 4);
  }
};
}  // namespace keypod
